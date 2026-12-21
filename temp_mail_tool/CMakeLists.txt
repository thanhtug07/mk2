cmake_minimum_required(VERSION 3.20)
project(TempMailTool VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
  message(FATAL_ERROR "TempMailTool is a Windows app (WinHTTP + D3D11). Build on Windows with MSVC.")
endif()

# --- Dependencies via FetchContent (no manual install needed) ---
include(FetchContent)

# nlohmann/json (single-header, header-only)
FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# Dear ImGui (docking branch not needed; master is fine)
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.90.6
)
FetchContent_MakeAvailable(imgui)

set(IMGUI_SOURCES
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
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

# --- Pure-logic test (builds anywhere, incl. Linux CI) ---
# code_extractor has no Windows deps, so it can be tested on Linux.
add_executable(code_extractor_test
  tests/test_code_extractor.cpp
  src/code_extractor.cpp
)
target_include_directories(code_extractor_test PRIVATE src)
enable_testing()
add_test(NAME code_extractor COMMAND code_extractor_test)
