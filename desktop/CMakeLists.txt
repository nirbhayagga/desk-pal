# Desk Pal for the computer: the board's firmware, built for Windows, macOS, Linux or the browser.
#
#   cmake -S desktop -B build/desktop -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/desktop
#
# It needs SDL 3.2 or later (an installed one, or set DESK_FETCH_SDL to build it), zlib, and
# Python 3 (desktop/stage.py prepares the firmware's sources: the public build, unless
# DESK_PERSONAL is on).
# ArduinoJson and TFT_eSPI's font come from PlatformIO's copies if a board build has fetched them,
# or from GitHub.
cmake_minimum_required(VERSION 3.20)
# One version for the board and the computer: the repository's VERSION file.
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/../VERSION DESK_VERSION)
string(STRIP "${DESK_VERSION}" DESK_VERSION)
project(desk_pal VERSION ${DESK_VERSION} LANGUAGES C CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../VERSION)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
  message(FATAL_ERROR "The firmware uses GCC's packed structs: build with GCC or Clang (MSYS2 on Windows).")
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(FW ${CMAKE_BINARY_DIR}/fw)
option(DESK_FETCH_SDL "Build SDL 3 from source instead of using an installed one" OFF)
# Your own build, with what the board's personal build uses (src/secrets.h, your pets and letters).
# It never checks for new versions: a public release would replace your pals and letters. Give it
# only to your own people; never put it in a release.
option(DESK_PERSONAL "Build with your own settings, pets and letters (desktop/stage.py --personal)" OFF)
# The public build says when GitHub has a newer release here; empty turns that off.
set(DESK_RELEASES "nirbhayagga/desk-pal" CACHE STRING "GitHub repository (owner/name) to check for new releases")
if(DESK_RELEASES AND NOT DESK_RELEASES MATCHES "^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
  message(FATAL_ERROR "DESK_RELEASES is owner/name, like nirbhayagga/desk-pal")
endif()
if(DESK_PERSONAL AND EMSCRIPTEN)
  message(FATAL_ERROR "DESK_PERSONAL is for the computer apps: the browser build ends up on a web server.")
endif()
set(DESK_LIBDEPS ${ROOT}/.pio/libdeps/app CACHE PATH "PlatformIO's library folder")

include(FetchContent)

# ---- the firmware's sources, made ready by stage.py ----
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(STAGE ${Python3_EXECUTABLE} -I -B ${CMAKE_CURRENT_SOURCE_DIR}/stage.py ${FW})
if(DESK_PERSONAL)
  list(APPEND STAGE --personal)
endif()
execute_process(COMMAND ${STAGE} RESULT_VARIABLE staged)
if(staged)
  message(FATAL_ERROR "desktop/stage.py failed")
endif()
add_custom_target(stage COMMAND ${STAGE} COMMENT "Staging the firmware's sources")
file(GLOB FW_SOURCES CONFIGURE_DEPENDS ${FW}/*.cpp)
# Rerun cmake when the firmware gains or loses a file.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ROOT}/src)

# ---- libraries ----
if(EXISTS ${DESK_LIBDEPS}/ArduinoJson/src/ArduinoJson.h)
  set(ARDUINOJSON_SRC ${DESK_LIBDEPS}/ArduinoJson/src)
else()
  FetchContent_Declare(arduinojson URL https://github.com/bblanchon/ArduinoJson/archive/refs/tags/v7.4.3.tar.gz)
  FetchContent_GetProperties(arduinojson)
  if(NOT arduinojson_POPULATED)
    FetchContent_Populate(arduinojson)
  endif()
  set(ARDUINOJSON_SRC ${arduinojson_SOURCE_DIR}/src)
endif()
if(EXISTS ${DESK_LIBDEPS}/TFT_eSPI/Fonts/glcdfont.c)
  set(TFT_ESPI_DIR ${DESK_LIBDEPS}/TFT_eSPI)
else()
  FetchContent_Declare(tft_espi URL https://github.com/Bodmer/TFT_eSPI/archive/refs/tags/V2.5.43.tar.gz)
  FetchContent_GetProperties(tft_espi)
  if(NOT tft_espi_POPULATED)
    FetchContent_Populate(tft_espi)
  endif()
  set(TFT_ESPI_DIR ${tft_espi_SOURCE_DIR})
endif()

if(EMSCRIPTEN)
  set(DESK_FETCH_SDL ON)
endif()
if(NOT DESK_FETCH_SDL)
  find_package(SDL3 3.2 CONFIG QUIET)
  if(NOT SDL3_FOUND AND SDL3_INCLUDE_DIR AND SDL3_LIBRARY)  # headers and a library, by hand
    add_library(SDL3::SDL3 UNKNOWN IMPORTED)
    set_target_properties(SDL3::SDL3 PROPERTIES IMPORTED_LOCATION ${SDL3_LIBRARY} INTERFACE_INCLUDE_DIRECTORIES ${SDL3_INCLUDE_DIR})
    set(SDL3_FOUND ON)
  endif()
  if(NOT SDL3_FOUND)
    message(STATUS "No SDL 3 installed: building it")
    set(DESK_FETCH_SDL ON)
  endif()
endif()
if(DESK_FETCH_SDL)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(sdl3 URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.10/SDL3-3.4.10.tar.gz)
  FetchContent_MakeAvailable(sdl3)
endif()

if(NOT EMSCRIPTEN)
  if(WIN32)
    # Windows has no zlib of its own: link it in, or the .exe won't start outside MSYS2 (CMake 3.24+).
    set(ZLIB_USE_STATIC_LIBS ON)
  endif()
  find_package(ZLIB REQUIRED)
  find_package(Threads REQUIRED)
endif()

# ---- the app ----
set(DESK_SOURCES
  desk.cpp roam.cpp wins.cpp net_desk.cpp netbg_desk.cpp houseudp_desk.cpp proc.cpp selfupdate.cpp
  shim/shim.cpp shim/tft.cpp shim/net_shims.cpp shim/glcdfont.cpp)
add_executable(desk-pal WIN32 MACOSX_BUNDLE ${FW_SOURCES} ${DESK_SOURCES})
add_dependencies(desk-pal stage)
target_include_directories(desk-pal PRIVATE shim ${FW} ${ARDUINOJSON_SRC} ${CMAKE_CURRENT_SOURCE_DIR} ${TFT_ESPI_DIR})
if(DESK_PERSONAL)
  target_compile_definitions(desk-pal PRIVATE DESKTOP=1)
else()
  target_compile_definitions(desk-pal PRIVATE PUBLIC_BUILD=1 DESKTOP=1 DESK_RELEASES="${DESK_RELEASES}")
endif()
# The board's own sources (and the desktop's stand-ins for its modules) get the time shims first.
set_source_files_properties(${FW_SOURCES} net_desk.cpp netbg_desk.cpp PROPERTIES
  COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/shim/force.h")
if(NOT APPLE AND NOT EMSCRIPTEN)
  target_link_options(desk-pal PRIVATE $<$<CONFIG:Release,MinSizeRel>:-s>)  # no debug symbols in what's handed out
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(desk-pal PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -Wno-format-truncation)
endif()
if(TARGET SDL3::SDL3-static)
  target_link_libraries(desk-pal PRIVATE SDL3::SDL3-static)
else()
  target_link_libraries(desk-pal PRIVATE SDL3::SDL3)
endif()

if(EMSCRIPTEN)
  set_target_properties(desk-pal PROPERTIES SUFFIX ".html")
  target_compile_options(desk-pal PRIVATE -sUSE_ZLIB=1)
  target_link_options(desk-pal PRIVATE -sUSE_ZLIB=1 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=33554432
    --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html)
else()
  target_link_libraries(desk-pal PRIVATE ZLIB::ZLIB Threads::Threads ${CMAKE_DL_LIBS})
endif()
if(WIN32)
  enable_language(RC)
  target_link_libraries(desk-pal PRIVATE ws2_32 dwmapi bcrypt)
  target_link_options(desk-pal PRIVATE -static)  # one .exe, no DLLs to carry around
  configure_file(app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)  # the version from VERSION
  target_sources(desk-pal PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
endif()
if(APPLE)
  set_target_properties(desk-pal PROPERTIES
    OUTPUT_NAME "Desk Pal"
    MACOSX_BUNDLE_BUNDLE_NAME "Desk Pal"
    MACOSX_BUNDLE_GUI_IDENTIFIER "desk.pal"
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
  target_link_libraries(desk-pal PRIVATE "-framework ApplicationServices")
endif()
