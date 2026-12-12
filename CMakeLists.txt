cmake_minimum_required(VERSION 3.20)
project(JangbaekRPG LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# --- 1. raylib (5.5) ---
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
)

# --- 2. nlohmann/json (3.11.3, header-only) ---
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(raylib nlohmann_json)

# 3-Edition Build Separation: ADMIN (dev/QA) | DEMO (shipping + demo guides/roadmap) | RELEASE (pure shipping)
set(JANGBAEK_BUILD_EDITION "ADMIN" CACHE STRING "Build edition: ADMIN | DEMO | RELEASE")
option(JANGBAEK_ENABLE_ADMIN_MODE "Compile isolated F10 Admin Test Mode module (src/dev/AdminToolModule.cpp)" ON)
option(JANGBAEK_ENABLE_SMOKE_TEST "Compile built-in --smoke-test automated verification runner" ON)
option(JANGBAEK_ENABLE_RL_ENV "Compile built-in --rl-env headless RL training bridge" ON)
option(JANGBAEK_DEMO_BUILD "Compile isolated Demo Edition overlay/guide/roadmap module (src/edition/DemoOverlayModule.cpp)" OFF)
option(JANGBAEK_SHIPPING_BUILD "Enable shipping mode (packed encrypted data.pak/assets.pak & encrypted saves)" OFF)
set(JANGBAEK_CLIENT_VERSION "0.1.0" CACHE STRING "Compiled client semantic version")
set(JANGBAEK_DATA_SCHEMA_VERSION "1" CACHE STRING "Compiled data schema compatibility version")
set(JANGBAEK_PATCH_MANIFEST_URL "" CACHE STRING "Default remote patch manifest.json URL for shipping builds")

set(JANGBAEK_SOURCES
    src/main.cpp
    src/core/GameManager.cpp
    src/core/CryptoAEAD.cpp
    src/core/AssetPack.cpp
    src/core/PatchClient.cpp
    src/core/RLPolicyModel.cpp
    src/core/Win32Ime.cpp
    src/managers/ResourceManager.cpp
    src/managers/AudioManager.cpp
    src/managers/DataManager.cpp
    src/managers/MapManager.cpp
    src/managers/EntityManager.cpp
    src/managers/CombatManager.cpp
    src/managers/SkillManager.cpp
    src/managers/QuestManager.cpp
    src/managers/EconomyManager.cpp
    src/managers/InputManager.cpp
    src/managers/SaveManager.cpp
    src/managers/UIManager.cpp
)

if(JANGBAEK_ENABLE_ADMIN_MODE AND NOT JANGBAEK_SHIPPING_BUILD)
    list(APPEND JANGBAEK_SOURCES src/dev/AdminToolModule.cpp)
endif()
if(JANGBAEK_ENABLE_SMOKE_TEST)
    list(APPEND JANGBAEK_SOURCES src/dev/SmokeTestRunner.cpp)
endif()
if(JANGBAEK_ENABLE_RL_ENV)
    list(APPEND JANGBAEK_SOURCES src/dev/HeadlessRLEnvRunner.cpp)
endif()
if(JANGBAEK_DEMO_BUILD)
    list(APPEND JANGBAEK_SOURCES src/edition/DemoOverlayModule.cpp)
endif()

add_executable(${PROJECT_NAME} ${JANGBAEK_SOURCES})

if(JANGBAEK_ENABLE_ADMIN_MODE AND NOT JANGBAEK_SHIPPING_BUILD)
    target_compile_definitions(${PROJECT_NAME} PRIVATE JANGBAEK_ENABLE_ADMIN_MODE=1)
endif()
if(JANGBAEK_ENABLE_SMOKE_TEST)
    target_compile_definitions(${PROJECT_NAME} PRIVATE JANGBAEK_ENABLE_SMOKE_TEST=1)
endif()
if(JANGBAEK_ENABLE_RL_ENV)
    target_compile_definitions(${PROJECT_NAME} PRIVATE JANGBAEK_ENABLE_RL_ENV=1)
endif()
if(JANGBAEK_DEMO_BUILD)
    target_compile_definitions(${PROJECT_NAME} PRIVATE JANGBAEK_DEMO_BUILD=1)
endif()
if(JANGBAEK_SHIPPING_BUILD)
    target_compile_definitions(${PROJECT_NAME} PRIVATE JANGBAEK_SHIPPING_BUILD=1)
endif()
target_compile_definitions(${PROJECT_NAME} PRIVATE
    JANGBAEK_BUILD_EDITION="${JANGBAEK_BUILD_EDITION}"
    JANGBAEK_CLIENT_VERSION="${JANGBAEK_CLIENT_VERSION}"
    JANGBAEK_DATA_SCHEMA_VERSION=${JANGBAEK_DATA_SCHEMA_VERSION}
    JANGBAEK_PATCH_MANIFEST_URL="${JANGBAEK_PATCH_MANIFEST_URL}"
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    raylib
    nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE imm32 winhttp bcrypt shell32)
endif()

if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /W3)
    target_compile_definitions(${PROJECT_NAME} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
endif()

if(NOT JANGBAEK_SHIPPING_BUILD)
    # In Admin/dev builds, mirror loose data/ and assets/ cleanly alongside the built executable
    add_custom_target(SyncRuntimeAssets ALL
        COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/data"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/data"
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>/data"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
        COMMENT "Clean-syncing data/ and assets/ to executable directory"
    )
    add_dependencies(SyncRuntimeAssets ${PROJECT_NAME})
endif()
