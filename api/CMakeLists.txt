include(FetchContent)

# JSON and an embedded HTTP server; both header-only
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
)
set(JSON_SystemInclude ON CACHE BOOL "" FORCE)  # no clang-tidy warnings from json.hpp

FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG        v0.29.0
    GIT_SHALLOW    TRUE
)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(nlohmann_json httplib)

# Treat httplib.h as a system header so clang-tidy doesn't report on it
get_target_property(HTTPLIB_INCLUDES httplib INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(httplib PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${HTTPLIB_INCLUDES}")

find_package(Threads REQUIRED)

# GET /api/schema serves api/schema.json, compiled into the binary as bytes
# (MSVC limits the length of a single string literal). The web mock imports
# the same file, so both always describe the same parameters.
set(SI_SCHEMA_FILE ${CMAKE_CURRENT_SOURCE_DIR}/schema.json)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SI_SCHEMA_FILE})
file(READ ${SI_SCHEMA_FILE} SI_SCHEMA_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SI_SCHEMA_BYTES "${SI_SCHEMA_HEX}")
configure_file(src/schema_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/schema_data.cpp @ONLY)

si_add_module(api
    SOURCES
        src/config_json.cpp
        src/job_registry.cpp
        src/result_json.cpp
        src/server.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/schema_data.cpp
    DEPS si::gateway nlohmann_json::nlohmann_json httplib::httplib Threads::Threads)

add_executable(market-simulator src/main.cpp)
target_link_libraries(market-simulator PRIVATE si::api)
