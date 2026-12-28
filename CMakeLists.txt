cmake_minimum_required(VERSION 3.20)
project(market-simulator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
include(SiModule)

add_subdirectory(engine)
add_subdirectory(concurrency)
add_subdirectory(feed)
add_subdirectory(sim)
add_subdirectory(analytics)
add_subdirectory(experiments)
add_subdirectory(gateway)
add_subdirectory(bench)
add_subdirectory(api)
add_subdirectory(tools)

enable_testing()
add_subdirectory(tests)

find_program(PRE_COMMIT pre-commit)
if(PRE_COMMIT)
    set(PRE_COMMIT_CMD ${PRE_COMMIT})
else()
    # pre-commit may be installed but not on PATH (common on Windows)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        execute_process(
            COMMAND ${Python3_EXECUTABLE} -m pre_commit --version
            RESULT_VARIABLE PRE_COMMIT_MODULE_RESULT
            OUTPUT_QUIET ERROR_QUIET
        )
        if(PRE_COMMIT_MODULE_RESULT EQUAL 0)
            set(PRE_COMMIT_CMD ${Python3_EXECUTABLE} -m pre_commit)
        endif()
    endif()
endif()

if(PRE_COMMIT_CMD)
    # One call per hook type: several COMMANDs in a single execute_process run
    # as a pipeline (a | b | c), which makes pre-commit fail on Windows
    set(PRE_COMMIT_HOOKS_OK TRUE)
    foreach(HOOK_TYPE pre-commit commit-msg pre-push)
        execute_process(
            COMMAND ${PRE_COMMIT_CMD} install --hook-type ${HOOK_TYPE}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            RESULT_VARIABLE HOOK_RESULT
            OUTPUT_QUIET
        )
        if(NOT HOOK_RESULT EQUAL 0)
            set(PRE_COMMIT_HOOKS_OK FALSE)
            message(WARNING "could not install the ${HOOK_TYPE} hook (pre-commit exited with ${HOOK_RESULT})")
        endif()
    endforeach()
    if(PRE_COMMIT_HOOKS_OK)
        message(STATUS "pre-commit hooks installed")
    endif()
else()
    message(WARNING "pre-commit not found - install it: pip install pre-commit")
endif()
