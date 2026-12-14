param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')]
    [string]$ArchiveName = 'memory_lifecycle_manager-v1.0.0-2026-12-11',
    [string]$EvidenceDirectory = ''
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$outputRoot = Join-Path $projectRoot 'dist'
$stageRoot = Join-Path $outputRoot $ArchiveName
$zipPath = Join-Path $outputRoot ($ArchiveName + '.zip')
if ((Test-Path -LiteralPath $stageRoot) -or (Test-Path -LiteralPath $zipPath) -or
    (Test-Path -LiteralPath ($zipPath + '.sha256'))) {
    throw 'Archive already exists. Choose a new ArchiveName; existing outputs are preserved.'
}

# Explicit source allowlist; never include build trees or local IDE settings.
$sourceFiles = @()
foreach ($name in @('README.md', 'ARCHIVE.md', 'CMakeLists.txt', '.gitignore')) {
    $sourceFiles += Get-Item -LiteralPath (Join-Path $projectRoot $name) -Force
}
foreach ($name in @('src', 'docs', 'tests', 'scripts')) {
    $directory = Get-Item -LiteralPath (Join-Path $projectRoot $name)
    $entries = @($directory) + @(Get-ChildItem -LiteralPath $directory.FullName -Recurse -Force)
    foreach ($entry in $entries) {
        if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Reparse points are not allowed in the archive: $($entry.FullName)"
        }
        if (-not $entry.PSIsContainer) { $sourceFiles += $entry }
    }
}
foreach ($file in $sourceFiles) {
    if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Reparse points are not allowed: $($file.FullName)"
    }
}

$reports = @('test-results.txt', 'deferred-test-results.txt', 'implicit-test-results.txt')
$evidenceRoot = $null
if ($EvidenceDirectory) {
    $evidenceRoot = if ([IO.Path]::IsPathRooted($EvidenceDirectory)) {
        (Resolve-Path -LiteralPath $EvidenceDirectory).Path
    } else {
        (Resolve-Path -LiteralPath (Join-Path $projectRoot $EvidenceDirectory)).Path
    }
    foreach ($report in $reports) {
        $reportText = Get-Content -LiteralPath (Join-Path $evidenceRoot $report) -Raw
        if ($reportText -notmatch 'Totals: \d+ passed, 0 failed, 0 skipped') {
            throw "Missing successful test summary: $report"
        }
    }
    $screenshots = @(Get-ChildItem -LiteralPath (Join-Path $evidenceRoot 'screenshots') -Filter '*.png' -File)
    if ($screenshots.Count -ne 23) { throw 'Expected 23 screenshots for this release.' }
}

New-Item -ItemType Directory -Path $stageRoot -Force | Out-Null
foreach ($file in $sourceFiles) {
    $relative = $file.FullName.Substring($projectRoot.Length + 1)
    $destination = Join-Path $stageRoot $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath $file.FullName -Destination $destination
}
if ($evidenceRoot) {
    $validationRoot = Join-Path $stageRoot 'validation'
    $imageRoot = Join-Path $validationRoot 'screenshots'
    New-Item -ItemType Directory -Path $imageRoot -Force | Out-Null
    foreach ($report in $reports) {
        Copy-Item -LiteralPath (Join-Path $evidenceRoot $report) -Destination $validationRoot
    }
    foreach ($file in $screenshots) {
        Copy-Item -LiteralPath $file.FullName -Destination $imageRoot
    }
}

$utf8 = New-Object System.Text.UTF8Encoding($false)
$manifest = @(Get-ChildItem -LiteralPath $stageRoot -Recurse -File -Force |
    Sort-Object FullName | ForEach-Object {
        $relative = $_.FullName.Substring($stageRoot.Length + 1).Replace('\', '/')
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $relative"
    })
[IO.File]::WriteAllLines((Join-Path $stageRoot 'MANIFEST.sha256'), [string[]]$manifest, $utf8)
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stageRoot, $zipPath,
    [IO.Compression.CompressionLevel]::Optimal, $true, $utf8)
$zipHash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText(($zipPath + '.sha256'), "$zipHash  $ArchiveName.zip`n", $utf8)
Write-Output "Archive: $zipPath"
Write-Output "SHA256: $zipHash"
Write-Output "Payload files: $($manifest.Count)"
