cmake_minimum_required(VERSION 3.16)
project(alpha LANGUAGES C VERSION 0.1.253)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(alpha
    src/main.c
    src/lexer.c
    src/parser.c
    src/interp.c
    src/arena.c
    src/bytecode.c
    src/vm.c
    src/compiler_bc.c
    src/ir.c
    src/aot.c
    src/wasm.c
    src/pqc.c
    src/net.c
    src/ffi.c
    src/proc.c
    src/jit.c
)

if(NOT MSVC)
    target_compile_options(alpha PRIVATE -Wall -Wextra)
    target_link_libraries(alpha PRIVATE m)
    if(NOT WIN32)
        target_link_libraries(alpha PRIVATE dl)
    endif()
endif()

if(WIN32)
    target_link_libraries(alpha PRIVATE ws2_32)
    target_link_libraries(alpha PRIVATE user32 shell32)
endif()

# convenience: `cmake --build build --target test`
enable_testing()
if(WIN32)
    add_test(NAME alpha_tests
        COMMAND powershell -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/tests/run_tests.ps1
                -Alpha $<TARGET_FILE:alpha>
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
else()
    add_test(NAME alpha_tests
        COMMAND sh ${CMAKE_SOURCE_DIR}/tests/run_tests.sh $<TARGET_FILE:alpha>
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
