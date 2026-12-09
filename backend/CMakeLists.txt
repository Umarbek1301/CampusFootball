cmake_minimum_required(VERSION 3.16)
project(CampusFootballBackend LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(campus_football_core
    src/storage.cpp
    src/football_service.cpp
    src/crypto.cpp
    src/telegram_auth.cpp
    src/app_config.cpp
)
target_include_directories(campus_football_core PUBLIC include)

add_executable(campus_football_core_tests src/tests.cpp)
target_link_libraries(campus_football_core_tests PRIVATE campus_football_core)

add_executable(campus_football_api src/api_server.cpp)
target_link_libraries(campus_football_api PRIVATE campus_football_core)
if(WIN32)
    target_link_libraries(campus_football_api PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(campus_football_core PRIVATE /W4 /permissive-)
    target_compile_options(campus_football_core_tests PRIVATE /W4 /permissive-)
    target_compile_options(campus_football_api PRIVATE /W4 /permissive-)
else()
    target_compile_options(campus_football_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(campus_football_core_tests PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(campus_football_api PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_test(NAME campus_football_core_tests COMMAND campus_football_core_tests)
