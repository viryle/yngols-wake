cmake_minimum_required(VERSION 3.21)

project(YngolsWake VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(spdlog CONFIG REQUIRED)
find_package(directxtk CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_path(SIMPLEINI_INCLUDE_DIRS "SimpleIni.h" REQUIRED)

set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR ON CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)

include(FetchContent)
FetchContent_Declare(
    CommonLibSSE
    GIT_REPOSITORY https://github.com/alandtse/CommonLibSSE-NG.git
    GIT_TAG v9.1.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(CommonLibSSE)
include("${commonlibsse_SOURCE_DIR}/cmake/CommonLibSSE.cmake")

set(headers
    src/PCH.h
    src/Random.h
    src/Settings.h
    src/AssetCatalog.h
    src/WaterSampler.h
    src/LootStore.h
    src/ReferencePool.h
    src/BoidSchoolManager.h
    src/EcosystemManager.h
)

set(sources
    src/Settings.cpp
    src/AssetCatalog.cpp
    src/WaterSampler.cpp
    src/LootStore.cpp
    src/ReferencePool.cpp
    src/BoidSchoolManager.cpp
    src/EcosystemManager.cpp
    src/main.cpp
)

add_commonlibsse_plugin(${PROJECT_NAME}
    NAME "${PROJECT_NAME}"
    AUTHOR "viryle"
    SOURCES ${headers} ${sources}
    USE_ADDRESS_LIBRARY
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${SIMPLEINI_INCLUDE_DIRS}"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    nlohmann_json::nlohmann_json
)
