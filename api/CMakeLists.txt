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

si_add_module(api
    SOURCES
        src/config_json.cpp
        src/job_registry.cpp
        src/result_json.cpp
        src/server.cpp
    DEPS si::gateway nlohmann_json::nlohmann_json httplib::httplib Threads::Threads)

add_executable(market-simulator src/main.cpp)
target_link_libraries(market-simulator PRIVATE si::api)
