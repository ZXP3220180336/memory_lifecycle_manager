cmake_minimum_required(VERSION 3.21)
project(memory_lifecycle_manager VERSION 1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets)

add_library(memory_lessons
    src/common/trace.h src/common/trace.cpp
    src/common/lessonwidget.h src/common/lessonwidget.cpp
    src/demos/01_unique/uniquedemos.h src/demos/01_unique/uniquedemos.cpp
    src/demos/01_unique/parserownership.h src/demos/01_unique/parserownership.cpp
    src/demos/01_unique/parserdemos.h src/demos/01_unique/parserdemos.cpp
    src/demos/02_scoped/scopeddemos.h src/demos/02_scoped/scopeddemos.cpp
    src/demos/03_shared/shareddemos.h src/demos/03_shared/shareddemos.cpp
    src/demos/04_qshared/qshareddemos.h src/demos/04_qshared/qshareddemos.cpp
    src/demos/05_weak/weakdemos.h src/demos/05_weak/weakdemos.cpp
    src/demos/05_weak/stdweakdemos.cpp src/demos/05_weak/qtweakdemos.cpp
    src/demos/06_deferred/deferreddemos.h src/demos/06_deferred/deferreddemos.cpp
    src/demos/06_deferred/deferredwidget.h src/demos/06_deferred/deferredwidget.cpp
    src/demos/07_implicit/implicitdemos.h src/demos/07_implicit/implicitdemos.cpp
    src/demos/07_implicit/sharedrecord.h src/demos/07_implicit/sharedrecord.cpp
)
target_include_directories(memory_lessons PUBLIC src)
target_link_libraries(memory_lessons PUBLIC Qt6::Widgets)
if(MSVC)
    target_compile_options(memory_lessons PUBLIC /utf-8)
    target_compile_options(memory_lessons PRIVATE /W4)
else()
    target_compile_options(memory_lessons PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_executable(memory_demo src/app/main.cpp)
target_link_libraries(memory_demo PRIVATE memory_lessons)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(memory_tests tests/memorytests.cpp)
    target_link_libraries(memory_tests PRIVATE memory_lessons Qt6::Test)
    add_test(NAME memory_lifecycle COMMAND memory_tests -platform offscreen -o test-results.txt,txt -o -,txt)
    set_tests_properties(memory_lifecycle PROPERTIES TIMEOUT 30)
    add_executable(memory_deferred_tests tests/deferredtests.cpp)
    target_link_libraries(memory_deferred_tests PRIVATE memory_lessons Qt6::Test)
    add_test(NAME deferred_lifecycle COMMAND memory_deferred_tests -platform offscreen -o deferred-test-results.txt,txt -o -,txt)
    set_tests_properties(deferred_lifecycle PROPERTIES TIMEOUT 60)
    add_executable(memory_implicit_tests tests/implicittests.cpp)
    target_link_libraries(memory_implicit_tests PRIVATE memory_lessons Qt6::Test)
    add_test(NAME implicit_sharing COMMAND memory_implicit_tests -platform offscreen -o implicit-test-results.txt,txt -o -,txt)
    set_tests_properties(implicit_sharing PROPERTIES TIMEOUT 30)
endif()
