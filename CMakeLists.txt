cmake_minimum_required(VERSION 3.16)
project(remote_pc_control_server LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(rpc_server
    src/main.cpp
    src/server.cpp
    src/session.cpp
    src/command.cpp
    src/auth.cpp
    src/stats.cpp
    src/logger.cpp
    src/net.cpp
    src/platform.cpp
)

find_package(Threads REQUIRED)
target_link_libraries(rpc_server PRIVATE Threads::Threads)

if(WIN32)
    # Winsock2 plus the shell API used to launch applications.
    target_link_libraries(rpc_server PRIVATE ws2_32)
    target_compile_definitions(rpc_server PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

if(MSVC)
    target_compile_options(rpc_server PRIVATE /W4 /permissive-)
else()
    target_compile_options(rpc_server PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Integration test: starts the server on a free port and drives it over TCP.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    enable_testing()
    add_test(NAME smoke
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke_test.py
                     $<TARGET_FILE:rpc_server>)
endif()
