cmake_minimum_required(VERSION 3.21)
project(vimp_linux_core CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Same client version string the Windows client sends in HELLO (from cli/Cargo.toml).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../cli/Cargo.toml" VIMP_VERSION_LINE REGEX "^version *= *\"[^\"]+\"" LIMIT_COUNT 1)
string(REGEX REPLACE "^version *= *\"([^\"]+)\".*" "\\1" VIMP_VERSION "${VIMP_VERSION_LINE}")
if(NOT VIMP_VERSION)
  message(FATAL_ERROR "no version in ../cli/Cargo.toml")
endif()

add_library(vimp_linux_core STATIC
  core/handshake.cpp
  core/session.cpp
  core/spike_client.cpp
  core/relay.cpp
)
target_include_directories(vimp_linux_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/../client"
)
target_compile_definitions(vimp_linux_core PRIVATE VIMP_VERSION_STR="${VIMP_VERSION}")
target_compile_options(vimp_linux_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-handshake core/handshake_main.cpp)
target_link_libraries(vimp-linux-handshake PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-handshake PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-probe core/session_main.cpp)
target_link_libraries(vimp-linux-probe PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-probe PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-client core/spike_client_main.cpp)
target_link_libraries(vimp-linux-client PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-client PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-scripted-player tests/scripted_player.cpp)
target_link_libraries(vimp-linux-scripted-player PRIVATE vimp_linux_core)
add_executable(vimp-linux-helper core/helper_main.cpp)
target_link_libraries(vimp-linux-helper PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-helper PRIVATE -Wall -Wextra -Wpedantic)

# The box a server's C# runs in (linux/cs): the helper inside it, and the game side run against it with no game.
add_executable(vimp-linux-cs cs/cs_helper.cpp)
target_link_libraries(vimp-linux-cs PRIVATE ${CMAKE_DL_LIBS})
target_compile_options(vimp-linux-cs PRIVATE -Wall -Wextra -Wpedantic)
add_executable(vimp-cs-box-test cs/cs_box_test.cpp core/cs_linux.cpp)
target_compile_definitions(vimp-cs-box-test PRIVATE VIMP_CSHARP)
target_compile_options(vimp-cs-box-test PRIVATE -Wall -Wextra)

add_executable(vimp-linux-ghost-probe tests/ghost_probe.cpp)
target_link_libraries(vimp-linux-ghost-probe PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-ghost-probe PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-helper-check tests/helper_check.cpp)
target_link_libraries(vimp-linux-helper-check PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-helper-check PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-relay-check tests/relay_check.cpp)
target_link_libraries(vimp-linux-relay-check PRIVATE vimp_linux_core)
target_compile_definitions(vimp-linux-relay-check PRIVATE VIMP_VERSION_STR="${VIMP_VERSION}")
target_compile_options(vimp-linux-relay-check PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vimp-linux-pose-check tests/local_pose_check.cpp)
target_link_libraries(vimp-linux-pose-check PRIVATE vimp_linux_core)
target_compile_options(vimp-linux-pose-check PRIVATE -Wall -Wextra -Wpedantic)

include(CTest)
if(BUILD_TESTING)
  add_executable(vimp-linux-session-unit tests/session_unit.cpp)
  target_link_libraries(vimp-linux-session-unit PRIVATE vimp_linux_core)
  target_compile_options(vimp-linux-session-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME session_unit COMMAND vimp-linux-session-unit)

  add_executable(vimp-linux-local-pose-unit tests/local_pose_unit.cpp)
  target_link_libraries(vimp-linux-local-pose-unit PRIVATE vimp_linux_core)
  target_compile_options(vimp-linux-local-pose-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME local_pose_unit COMMAND vimp-linux-local-pose-unit)

  add_executable(vimp-linux-ghost-unit tests/ghost_unit.cpp)
  target_link_libraries(vimp-linux-ghost-unit PRIVATE vimp_linux_core)
  target_compile_options(vimp-linux-ghost-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME ghost_unit COMMAND vimp-linux-ghost-unit)

  add_executable(vimp-linux-helper-protocol-unit tests/helper_protocol_unit.cpp)
  target_link_libraries(vimp-linux-helper-protocol-unit PRIVATE vimp_linux_core)
  target_compile_options(vimp-linux-helper-protocol-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME helper_protocol_unit COMMAND vimp-linux-helper-protocol-unit)

  add_executable(vimp-linux-text-unit tests/text_unit.cpp core/text.cpp core/raster.cpp)
  target_include_directories(vimp-linux-text-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb")
  target_compile_definitions(vimp-linux-text-unit PRIVATE ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts")
  target_compile_options(vimp-linux-text-unit PRIVATE -Wall -Wextra)
  add_test(NAME text_unit COMMAND vimp-linux-text-unit)

  add_executable(vimp-linux-ui-render-unit tests/ui_render_unit.cpp core/ui_render.cpp core/text.cpp core/raster.cpp)
  target_include_directories(vimp-linux-ui-render-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb")
  target_compile_definitions(vimp-linux-ui-render-unit PRIVATE ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts")
  target_compile_options(vimp-linux-ui-render-unit PRIVATE -Wall -Wextra)
  add_test(NAME ui_render_unit COMMAND vimp-linux-ui-render-unit)

  add_executable(vimp-linux-ui-fonts-unit tests/ui_fonts_unit.cpp vimp-mod/port/ui_fonts.cpp core/text.cpp core/raster.cpp)
  target_include_directories(vimp-linux-ui-fonts-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb")
  target_compile_definitions(vimp-linux-ui-fonts-unit PRIVATE VIMP_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts")
  target_compile_options(vimp-linux-ui-fonts-unit PRIVATE -Wall -Wextra)
  add_test(NAME ui_fonts_unit COMMAND vimp-linux-ui-fonts-unit)

  add_executable(vimp-linux-ui-kit-unit tests/ui_kit_linux_unit.cpp vimp-mod/port/ui_fonts.cpp core/ui_render.cpp core/text.cpp core/raster.cpp)
  target_include_directories(vimp-linux-ui-kit-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/compat/include" "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/sdk/vicehook/inc" "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/port" "${CMAKE_CURRENT_SOURCE_DIR}/core" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb")
  target_compile_definitions(vimp-linux-ui-kit-unit PRIVATE PENGVIN_NATIVE=1 VIMP_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts")
  add_test(NAME ui_kit_linux_unit COMMAND vimp-linux-ui-kit-unit)

  add_executable(vimp-linux-stream-hook-unit tests/stream_hook_unit.cpp "${CMAKE_CURRENT_SOURCE_DIR}/../client/third_party/vise_vfs/stream_hook.cpp")
  target_include_directories(vimp-linux-stream-hook-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../client/third_party/vise_vfs" "${CMAKE_CURRENT_SOURCE_DIR}/../client/third_party/vise_vfs/include")
  target_compile_definitions(vimp-linux-stream-hook-unit PRIVATE VIMP_PENGVIN=1)
  set_target_properties(vimp-linux-stream-hook-unit PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  target_link_libraries(vimp-linux-stream-hook-unit PRIVATE pthread)
  add_test(NAME stream_hook_unit COMMAND vimp-linux-stream-hook-unit)

  add_executable(vimp-linux-nui-core-unit tests/nui_core_unit.cpp)
  target_compile_options(vimp-linux-nui-core-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME nui_core_unit COMMAND vimp-linux-nui-core-unit)

  add_executable(vimp-linux-integrity-unit tests/integrity_linux_unit.cpp)
  target_include_directories(vimp-linux-integrity-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../client")
  add_test(NAME integrity_linux_unit COMMAND vimp-linux-integrity-unit)

  add_executable(vimp-linux-crashwatch-unit tests/crashwatch_linux_unit.cpp)
  target_include_directories(vimp-linux-crashwatch-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/compat/include" "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/sdk/vicehook/inc")
  target_compile_definitions(vimp-linux-crashwatch-unit PRIVATE PENGVIN_NATIVE=1)
  target_link_libraries(vimp-linux-crashwatch-unit PRIVATE pthread dl)
  add_test(NAME crashwatch_linux_unit COMMAND vimp-linux-crashwatch-unit)

  add_executable(vimp-linux-mouseblock-unit tests/mouseblock_linux_unit.cpp)
  target_include_directories(vimp-linux-mouseblock-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/compat/include" "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/sdk/vicehook/inc")
  target_compile_definitions(vimp-linux-mouseblock-unit PRIVATE PENGVIN_NATIVE=1)
  add_test(NAME mouseblock_linux_unit COMMAND vimp-linux-mouseblock-unit)

  add_executable(vimp-linux-clipboard-unit tests/clipboard_unit.cpp core/clipboard.cpp)
  target_compile_options(vimp-linux-clipboard-unit PRIVATE -Wall -Wextra)
  add_test(NAME clipboard_unit COMMAND vimp-linux-clipboard-unit)

  add_executable(vimp-linux-raster-unit tests/raster_unit.cpp core/raster.cpp)
  target_compile_options(vimp-linux-raster-unit PRIVATE -Wall -Wextra)
  add_test(NAME raster_unit COMMAND vimp-linux-raster-unit)

  add_executable(vimp-linux-pads-logic-unit tests/pads_logic_unit.cpp)
  target_include_directories(vimp-linux-pads-logic-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/compat/include" "${CMAKE_CURRENT_SOURCE_DIR}/../client")
  target_compile_options(vimp-linux-pads-logic-unit PRIVATE -Wall -Wextra)
  add_test(NAME pads_logic_unit COMMAND vimp-linux-pads-logic-unit)

  add_executable(vimp-linux-win32-compat-unit tests/win32_compat_unit.cpp vimp-mod/compat/win32_more.cpp)
  target_include_directories(vimp-linux-win32-compat-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vimp-mod/compat/include")
  target_link_libraries(vimp-linux-win32-compat-unit PRIVATE pthread)
  target_compile_options(vimp-linux-win32-compat-unit PRIVATE -Wall -Wextra)
  add_test(NAME win32_compat_unit COMMAND vimp-linux-win32-compat-unit)

  add_executable(vimp-linux-http-get-unit tests/http_get_unit.cpp)
  target_include_directories(vimp-linux-http-get-unit PRIVATE core)
  target_link_libraries(vimp-linux-http-get-unit PRIVATE pthread)
  add_test(NAME http_get_unit COMMAND vimp-linux-http-get-unit)

  add_executable(vimp-linux-stream-fetch-unit tests/stream_fetch_unit.cpp)
  target_link_libraries(vimp-linux-stream-fetch-unit PRIVATE vimp_linux_core pthread)
  add_test(NAME stream_fetch_unit COMMAND vimp-linux-stream-fetch-unit)

  add_executable(vimp-linux-js-loader-unit tests/js_loader_unit.cpp vimp-mod/port/js_loader.cpp)
  target_include_directories(vimp-linux-js-loader-unit PRIVATE js ../client)
  target_compile_definitions(vimp-linux-js-loader-unit PRIVATE VIMP_JS)
  target_link_libraries(vimp-linux-js-loader-unit PRIVATE ${CMAKE_DL_LIBS})
  add_test(NAME js_loader_unit COMMAND vimp-linux-js-loader-unit)

  add_executable(vimp-linux-relay-unit tests/relay_unit.cpp)
  target_link_libraries(vimp-linux-relay-unit PRIVATE vimp_linux_core)
  target_compile_options(vimp-linux-relay-unit PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME relay_unit COMMAND vimp-linux-relay-unit)

  if(VIMP_SERVER_BIN)
    add_test(NAME handshake_integration
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/handshake_integration.sh"
              "$<TARGET_FILE:vimp-linux-handshake>" "${VIMP_SERVER_BIN}")
    add_test(NAME spike_client_integration
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/spike_client_integration.sh"
              "$<TARGET_FILE:vimp-linux-client>" "${VIMP_SERVER_BIN}"
              "$<TARGET_FILE:vimp-linux-pose-check>"
              "$<TARGET_FILE:vimp-linux-helper-check>"
              "$<TARGET_FILE:vimp-linux-helper>")
    add_test(NAME relay_integration
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/relay_integration.sh"
              "$<TARGET_FILE:vimp-linux-relay-check>" "$<TARGET_FILE:vimp-linux-helper>" "${VIMP_SERVER_BIN}")
    add_test(NAME session_integration
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/session_integration.sh"
              "$<TARGET_FILE:vimp-linux-probe>" "${VIMP_SERVER_BIN}")
  endif()
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(VIMP_OPUS QUIET IMPORTED_TARGET opus)
  if(VIMP_OPUS_FOUND)
    add_executable(vimp-linux-voice-core-unit tests/voice_core_unit.cpp ../client/voice.cpp)
    target_include_directories(vimp-linux-voice-core-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../client")
    target_compile_options(vimp-linux-voice-core-unit PRIVATE -Wall -Wextra)
    target_link_libraries(vimp-linux-voice-core-unit PRIVATE PkgConfig::VIMP_OPUS pthread)
    add_test(NAME voice_core_unit COMMAND vimp-linux-voice-core-unit)
    add_executable(vimp-linux-voice-pump-unit tests/voice_pump_unit.cpp ../client/voice.cpp)
    target_include_directories(vimp-linux-voice-pump-unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../client" "${CMAKE_CURRENT_SOURCE_DIR}/core")
    target_compile_options(vimp-linux-voice-pump-unit PRIVATE -Wall -Wextra)
    target_link_libraries(vimp-linux-voice-pump-unit PRIVATE PkgConfig::VIMP_OPUS pthread)
    add_test(NAME voice_pump_unit COMMAND vimp-linux-voice-pump-unit)
  endif()
  pkg_check_modules(VIMP_NUI_GTK QUIET IMPORTED_TARGET gtk+-3.0 webkit2gtk-4.1)
  if(VIMP_NUI_GTK_FOUND)
    add_executable(vimp-linux-nui nui/nui_helper.cpp)
    target_link_libraries(vimp-linux-nui PRIVATE PkgConfig::VIMP_NUI_GTK pthread)
    target_compile_options(vimp-linux-nui PRIVATE -Wall -Wextra -Wpedantic -Wno-deprecated-declarations)
  else()
    message(STATUS "gtk+-3.0 and webkit2gtk-4.1 not found: vimp-linux-nui (resource pages) is not built")
  endif()
endif()
