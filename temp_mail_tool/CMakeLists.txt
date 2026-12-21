cmake_minimum_required(VERSION 3.20)
cmake_policy(SET CMP0091 NEW)

# Use the static MSVC runtime so the installed Windows exe does not depend on
# the user having a matching Visual C++ redistributable already installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)

project(TempMailTool VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Pure logic and provider-independent Python tests can run on Linux/macOS too.
add_executable(code_extractor_test
  tests/test_code_extractor.cpp
  src/code_extractor.cpp
)
target_include_directories(code_extractor_test PRIVATE src)
enable_testing()
add_test(NAME code_extractor COMMAND code_extractor_test)
find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(
    NAME temp_mail_cli_tests
    COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tests" -p "test_*.py"
  )
endif()

if(NOT WIN32)
  message(STATUS "TempMailTool GUI is Windows-only; configured code_extractor_test only.")
  return()
endif()

# --- Windows GUI dependencies via FetchContent ---
include(FetchContent)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# Dear ImGui does not provide a top-level CMakeLists.txt, so populate its
# source tree without adding it as a CMake subproject.
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.90.6
  GIT_SHALLOW TRUE
)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
  FetchContent_Populate(imgui)
endif()

set(IMGUI_SOURCES
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)

add_executable(TempMailTool WIN32
  src/main.cpp
  src/app.cpp
  src/http_client.cpp
  src/providers.cpp
  src/code_extractor.cpp
  src/clipboard.cpp
  ${IMGUI_SOURCES}
)

target_include_directories(TempMailTool PRIVATE
  src
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(TempMailTool PRIVATE
  nlohmann_json::nlohmann_json
  winhttp
  d3d11
  dxgi
  d3dcompiler
  dwmapi
)

target_compile_definitions(TempMailTool PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
)

if(MSVC)
  target_compile_options(TempMailTool PRIVATE /W4 /permissive- /utf-8)
endif()
