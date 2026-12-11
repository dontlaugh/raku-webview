cmake_minimum_required(VERSION 3.25)
project(raku-webview LANGUAGES CXX VERSION 0.1.0)

include(FetchContent)

# --------------------------------------------------------------------------------------------------------
# saucer (webview)
# > Use a local checkout with -DFETCHCONTENT_SOURCE_DIR_SAUCER=/path/to/saucer
# --------------------------------------------------------------------------------------------------------

FetchContent_Declare(
  saucer
  GIT_REPOSITORY "https://github.com/saucer/saucer"
  GIT_TAG        v8.0.5
  GIT_SHALLOW    ON
)

FetchContent_MakeAvailable(saucer)

# --------------------------------------------------------------------------------------------------------
# Raku++ (headers + prebuilt librakupp from the release archive)
# > Use your own install/unpacked archive with -DRAKUPP_ROOT=/path (needs include/rakupp and lib/librakupp.*)
# --------------------------------------------------------------------------------------------------------

set(RAKUPP_VERSION "5.12.0" CACHE STRING "Raku++ release to download")
set(RAKUPP_ROOT    ""       CACHE PATH   "Existing Raku++ prefix (skips the download)")

if (NOT RAKUPP_ROOT)
  if (APPLE)
    set(rakupp_archive "macos-universal")
    set(rakupp_sha256  "e0c39557a8d2e08d0e7eb6a2f2c476b4f85cd065f829b319e87b950eae92e0de")
  elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    set(rakupp_archive "linux-x86_64")
    set(rakupp_sha256  "15e9311ffe3dac7f966086aa72f1441e029621e4c3203aeecfe79c71bf5a9644")
  elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(rakupp_archive "linux-aarch64")
    set(rakupp_sha256  "5fee3839d535c4e56e0ea465671e698791c0361875fbf9185dbd3f328ff401bd")
  else()
    message(FATAL_ERROR "No prebuilt Raku++ known for this platform, please set -DRAKUPP_ROOT")
  endif()

  set(rakupp_url "https://github.com/ash/rakupp/releases/download/v${RAKUPP_VERSION}/rakupp-${RAKUPP_VERSION}-${rakupp_archive}.tar.gz")

  if (RAKUPP_VERSION STREQUAL "5.12.0")
    FetchContent_Declare(rakupp_prebuilt URL "${rakupp_url}" URL_HASH "SHA256=${rakupp_sha256}")
  else()
    FetchContent_Declare(rakupp_prebuilt URL "${rakupp_url}")
  endif()

  FetchContent_MakeAvailable(rakupp_prebuilt)
  set(RAKUPP_ROOT "${rakupp_prebuilt_SOURCE_DIR}")
endif()

find_library(RAKUPP_LIBRARY     NAMES rakupp          PATHS "${RAKUPP_ROOT}/lib"     NO_DEFAULT_PATH REQUIRED)
find_path(RAKUPP_INCLUDE_DIR    NAMES rakupp/raku.hpp PATHS "${RAKUPP_ROOT}/include" NO_DEFAULT_PATH REQUIRED)

add_library(rakupp SHARED IMPORTED)
set_target_properties(rakupp PROPERTIES IMPORTED_LOCATION "${RAKUPP_LIBRARY}")
target_include_directories(rakupp INTERFACE "${RAKUPP_INCLUDE_DIR}")

# --------------------------------------------------------------------------------------------------------
# Application
# --------------------------------------------------------------------------------------------------------

add_executable(${PROJECT_NAME} "src/main.cpp")

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD 23 CXX_EXTENSIONS OFF CXX_STANDARD_REQUIRED ON)

target_link_libraries(${PROJECT_NAME} PRIVATE saucer rakupp)

# The UI and the Raku code are read at startup, so they can be edited without rebuilding.
target_compile_definitions(${PROJECT_NAME} PRIVATE APP_DIR="${CMAKE_CURRENT_SOURCE_DIR}/app")
