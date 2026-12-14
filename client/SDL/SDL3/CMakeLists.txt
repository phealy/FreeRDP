# FreeRDP: A Remote Desktop Protocol Implementation
# FreeRDP SDL Client
#
# Copyright 2022 Armin Novak <anovak@thincast.com>
# Copyright 2024 Armin Novak <anovak@thincast.com>
# Copyright 2024 Thincast Technologies GmbH
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
set(MODULE_NAME "sdl3-freerdp")

find_package(SDL3 REQUIRED)

find_package(Threads REQUIRED)

if(NOT WIN32 AND NOT APPLE AND NOT EMSCRIPTEN)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(SDL_GIO QUIET IMPORTED_TARGET gio-2.0)
  endif()
endif()

add_subdirectory(dialogs)
set(SRCS
    sdl_types.hpp
    sdl_utils.cpp
    sdl_utils.hpp
    sdl_input.cpp
    sdl_input.hpp
    sdl_input_mapping.hpp
    sdl_touch.cpp
    sdl_touch.hpp
    sdl_pen.cpp
    sdl_pen.hpp
    sdl_pointer.cpp
    sdl_pointer.hpp
    sdl_disp.cpp
    sdl_disp.hpp
    sdl_display_offsets.hpp
    sdl_monitor.cpp
    sdl_monitor.hpp
    sdl_freerdp.hpp
    sdl_freerdp.cpp
    sdl_channels.hpp
    sdl_channels.cpp
    sdl_window.hpp
    sdl_window.cpp
    sdl_overlay.hpp
    sdl_overlay.cpp
    sdl_overlay_model.hpp
    sdl_overlay_model.cpp
    sdl_clip.hpp
    sdl_clip.cpp
    sdl_clip_format_selection.hpp
    sdl_web_clip_offers.hpp
    sdl_context.hpp
    sdl_context.cpp
    sdl_render_service.cpp
    sdl_render_service.hpp
    sdl_rail.hpp
    sdl_rail.cpp
    sdl_rail_platform.hpp
    sdl_rail_platform.cpp
    sdl_rail_window.hpp
    sdl_rail_window.cpp
    sdl_rail_window_style.hpp
    sdl_rail_tray.hpp
    sdl_rail_tray.cpp
    sdl_wayland.hpp
    sdl_wayland.cpp
    sdl_win32.hpp
    sdl_win32.cpp
    sdl_x11.hpp
    sdl_x11.cpp
)

# Native X11 helpers for RAIL (_NET_WM_MOVERESIZE, compositor detection); no-op stubs without libX11.
set(SDL_X11_NATIVE OFF)
if(NOT WIN32 AND NOT APPLE)
  find_package(X11 QUIET)
  if(X11_FOUND)
    set(SDL_X11_NATIVE ON)
  endif()
endif()

# Native Wayland helpers for RAIL (xdg_toplevel.move/resize); no-op stubs without wayland-client.
set(SDL_WAYLAND_NATIVE OFF)
if(NOT WIN32 AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(WAYLAND_CLIENT QUIET wayland-client)
    # Host scanner and canonical protocol, so a cross build does not pick the target ones.
    pkg_get_variable(WAYLAND_SCANNER_BIN wayland-scanner wayland_scanner)
    pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
  endif()
  if(NOT WAYLAND_SCANNER_BIN)
    find_program(WAYLAND_SCANNER_BIN wayland-scanner)
  endif()
  # Prefer wayland-protocols; fall back to the copy bundled with uwac.
  if(WAYLAND_PROTOCOLS_DIR AND EXISTS ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml)
    set(XDG_SHELL_XML ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml)
  else()
    set(XDG_SHELL_XML ${CMAKE_SOURCE_DIR}/uwac/protocols/xdg-shell.xml)
  endif()
  if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER_BIN AND EXISTS ${XDG_SHELL_XML})
    set(SDL_WAYLAND_NATIVE ON)
    set(WAYLAND_SOURCE_NAME_NO_EXT ${CMAKE_CURRENT_BINARY_DIR}/wayland/xdg-shell-client-protocol)

    add_custom_command(
      OUTPUT ${WAYLAND_SOURCE_NAME_NO_EXT}.h COMMAND ${CMAKE_COMMAND} -E make_directory
                                                     ${CMAKE_CURRENT_BINARY_DIR}/wayland
      COMMAND ${WAYLAND_SCANNER_BIN} client-header ${XDG_SHELL_XML} ${WAYLAND_SOURCE_NAME_NO_EXT}.h
      DEPENDS ${XDG_SHELL_XML}
    )
    add_custom_command(
      OUTPUT ${WAYLAND_SOURCE_NAME_NO_EXT}.c COMMAND ${CMAKE_COMMAND} -E make_directory
                                                     ${CMAKE_CURRENT_BINARY_DIR}/wayland
      COMMAND ${WAYLAND_SCANNER_BIN} private-code ${XDG_SHELL_XML} ${WAYLAND_SOURCE_NAME_NO_EXT}.c
      DEPENDS ${XDG_SHELL_XML}
    )

    set(WAYLAND_SRCS ${WAYLAND_SOURCE_NAME_NO_EXT}.c ${WAYLAND_SOURCE_NAME_NO_EXT}.h)
    foreach(PROTOCOL wlr-layer-shell xdg-activation xdg-output)
      if(PROTOCOL STREQUAL "wlr-layer-shell")
        set(PROTOCOL_XML ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml)
      elseif(PROTOCOL STREQUAL "xdg-activation")
        set(PROTOCOL_XML ${CMAKE_CURRENT_SOURCE_DIR}/protocols/xdg-activation-v1.xml)
      else()
        set(PROTOCOL_XML ${CMAKE_CURRENT_SOURCE_DIR}/protocols/xdg-output-unstable-v1.xml)
      endif()
      set(PROTOCOL_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/wayland/${PROTOCOL}-client-protocol)
      add_custom_command(
        OUTPUT ${PROTOCOL_OUTPUT}.h ${PROTOCOL_OUTPUT}.c
        COMMAND ${WAYLAND_SCANNER_BIN} client-header ${PROTOCOL_XML} ${PROTOCOL_OUTPUT}.h
        COMMAND ${WAYLAND_SCANNER_BIN} private-code ${PROTOCOL_XML} ${PROTOCOL_OUTPUT}.c
        DEPENDS ${PROTOCOL_XML}
      )
      list(APPEND WAYLAND_SRCS ${PROTOCOL_OUTPUT}.h ${PROTOCOL_OUTPUT}.c)
    endforeach()

    # Silence warnings from generated files:
    # 1. compile without warnings
    # 2. place files in binary subdirectory not in include path
    # 3. add the subdirectory as SYSTEM include directory, which silences warnings
    set_source_files_properties(${WAYLAND_SRCS} PROPERTIES COMPILE_FLAGS "-w")
    include_directories(SYSTEM ${CMAKE_CURRENT_BINARY_DIR}/wayland)
    list(APPEND SRCS ${WAYLAND_SRCS})
  endif()
endif()

add_win_console_manifest(SRCS)

list(
  APPEND
  LIBS
  winpr
  freerdp
  freerdp-client
  Threads::Threads
  sdl3_client_res
  sdl3-dialogs
  sdl-common-prefs
)

if(NOT WITH_SDL_LINK_SHARED)
  list(APPEND LIBS SDL3::SDL3-static)
else()
  list(APPEND LIBS SDL3::SDL3)
endif()
set_target_properties(SDL3::Headers PROPERTIES SYSTEM TRUE)

include_directories(${CMAKE_CURRENT_BINARY_DIR})

addtargetwithresourcefile(${MODULE_NAME} "${WIN32_GUI_FLAG}" "${PROJECT_VERSION}" SRCS)

if(SDL_WAYLAND_NATIVE)
  target_compile_definitions(${MODULE_NAME} PRIVATE WITH_SDL_WAYLAND_NATIVE)
  target_include_directories(${MODULE_NAME} PRIVATE ${WAYLAND_CLIENT_INCLUDE_DIRS})
  list(APPEND LIBS ${WAYLAND_CLIENT_LIBRARIES})
endif()

if(SDL_X11_NATIVE)
  target_compile_definitions(${MODULE_NAME} PRIVATE WITH_SDL_X11_NATIVE)
  target_include_directories(${MODULE_NAME} PRIVATE ${X11_INCLUDE_DIR})
  list(APPEND LIBS ${X11_LIBRARIES})
endif()

target_link_libraries(${MODULE_NAME} PRIVATE ${LIBS})
if(SDL_GIO_FOUND)
  target_compile_definitions(${MODULE_NAME} PRIVATE WITH_SDL_GIO_TRAY)
  target_link_libraries(${MODULE_NAME} PRIVATE PkgConfig::SDL_GIO)
endif()

if(EMSCRIPTEN)
  # JavaScript side of the browser clipboard in sdl_clip.cpp and of the page's monitors in
  # sdl_context.cpp
  foreach(_js sdl_clip_emscripten.js sdl_monitors_emscripten.js)
    target_link_options(${MODULE_NAME} PRIVATE "--js-library=${CMAKE_CURRENT_SOURCE_DIR}/${_js}")
    set_property(TARGET ${MODULE_NAME} APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${_js})
  endforeach()
  get_property(_assets GLOBAL PROPERTY FREERDP_EMSCRIPTEN_ASSETS)
  foreach(_asset ${_assets})
    add_custom_command(
      TARGET ${MODULE_NAME} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_asset}
                                               $<TARGET_FILE_DIR:${MODULE_NAME}>
    )
  endforeach()
  install(FILES ${_assets} DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT client)
endif()

set_property(TARGET ${MODULE_NAME} PROPERTY FOLDER "Client/SDL")
get_target_property(SDL_CLIENT_BINARY_NAME ${MODULE_NAME} OUTPUT_NAME)
if(NOT WITH_CLIENT_SDL_VERSIONED)
  string(REPLACE "${MODULE_NAME}" "${PROJECT_NAME}" SDL_CLIENT_BINARY_NAME "${SDL_CLIENT_BINARY_NAME}")
  set_target_properties(${MODULE_NAME} PROPERTIES OUTPUT_NAME ${SDL_CLIENT_BINARY_NAME})
endif()

string(TIMESTAMP SDL_CLIENT_YEAR "%Y")
set(SDL_CLIENT_UUID "com.freerdp.client.sdl3")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/sdl_config.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/sdl_config.hpp @ONLY)

installwithrpath(TARGETS ${MODULE_NAME} DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT client)
install_freerdp_desktop("${MODULE_NAME}" "${SDL_CLIENT_UUID}")

if(BUILD_TESTING_INTERNAL OR BUILD_TESTING)
  if(SDL_GIO_FOUND)
    add_executable(TestSDLRailTray test/TestSDLRailTray.cpp sdl_rail_tray.cpp sdl_utils.cpp)
    target_compile_definitions(TestSDLRailTray PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLRailTray PRIVATE ${LIBS} PkgConfig::SDL_GIO)
    set_target_properties(TestSDLRailTray PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
    add_test(NAME TestSDLRailTray COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRailTray)
  endif()


  set(TestSDLRailWindow_SRCS ${SRCS})
  list(REMOVE_ITEM TestSDLRailWindow_SRCS sdl_freerdp.cpp)
  add_executable(TestSDLRailWindow test/TestSDLRailWindow.cpp ${TestSDLRailWindow_SRCS})
  target_link_libraries(TestSDLRailWindow PRIVATE ${LIBS})
  if(UNIX AND NOT APPLE)
    target_compile_definitions(TestSDLRailWindow PRIVATE SDL_TEST_WRAP_ICON)
    target_link_options(TestSDLRailWindow PRIVATE "-Wl,--wrap=SDL_SetWindowIcon" "-Wl,--wrap=SDL_SetHint" "-Wl,--wrap=SDL_RenderPresent")
  endif()

  if(SDL_WAYLAND_NATIVE)
    target_compile_definitions(TestSDLRailWindow PRIVATE WITH_SDL_WAYLAND_NATIVE)
  endif()
  if(SDL_X11_NATIVE)
    target_compile_definitions(TestSDLRailWindow PRIVATE WITH_SDL_X11_NATIVE)
  endif()
  if(TARGET PkgConfig::SDL_GIO)
    target_compile_definitions(TestSDLRailWindow PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLRailWindow PRIVATE PkgConfig::SDL_GIO)
  endif()
  set_target_properties(TestSDLRailWindow PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLRailWindow COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRailWindow)
  set_tests_properties(TestSDLRailWindow PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=wayland;SDL_RENDER_DRIVER=software"
                                          SKIP_RETURN_CODE 77)

  set(TestSDLRailGeometry_SRCS ${SRCS})
  list(REMOVE_ITEM TestSDLRailGeometry_SRCS sdl_freerdp.cpp)
  add_executable(TestSDLRailGeometry test/TestSDLRailGeometry.cpp ${TestSDLRailGeometry_SRCS})
  target_link_libraries(TestSDLRailGeometry PRIVATE ${LIBS})
  if(SDL_WAYLAND_NATIVE)
    target_compile_definitions(TestSDLRailGeometry PRIVATE WITH_SDL_WAYLAND_NATIVE)
  endif()
  if(SDL_X11_NATIVE)
    target_compile_definitions(TestSDLRailGeometry PRIVATE WITH_SDL_X11_NATIVE)
  endif()
  if(TARGET PkgConfig::SDL_GIO)
    target_compile_definitions(TestSDLRailGeometry PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLRailGeometry PRIVATE PkgConfig::SDL_GIO)
  endif()
  set_target_properties(TestSDLRailGeometry PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLRailGeometry COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRailGeometry)
  set_tests_properties(TestSDLRailGeometry PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=wayland;SDL_RENDER_DRIVER=software"
                                          SKIP_RETURN_CODE 77)

  set(TestSDLRemoteAppVideo_SRCS ${SRCS})
  list(REMOVE_ITEM TestSDLRemoteAppVideo_SRCS sdl_freerdp.cpp)
  add_executable(TestSDLRemoteAppVideo test/TestSDLRemoteAppVideo.cpp ${TestSDLRemoteAppVideo_SRCS})
  target_link_libraries(TestSDLRemoteAppVideo PRIVATE ${LIBS})
  if(SDL_WAYLAND_NATIVE)
    target_compile_definitions(TestSDLRemoteAppVideo PRIVATE WITH_SDL_WAYLAND_NATIVE)
  endif()
  if(SDL_X11_NATIVE)
    target_compile_definitions(TestSDLRemoteAppVideo PRIVATE WITH_SDL_X11_NATIVE)
  endif()
  if(SDL_GIO_FOUND)
    target_compile_definitions(TestSDLRemoteAppVideo PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLRemoteAppVideo PRIVATE PkgConfig::SDL_GIO)
  endif()
  if(UNIX AND NOT APPLE)
    target_compile_definitions(TestSDLRemoteAppVideo PRIVATE SDL_TEST_WRAP_PRESENT)
    target_link_options(TestSDLRemoteAppVideo PRIVATE "-Wl,--wrap=SDL_RenderPresent")
  endif()
  set_target_properties(TestSDLRemoteAppVideo PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLRemoteAppVideo COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRemoteAppVideo)
  set_tests_properties(TestSDLRemoteAppVideo PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software"
                                          SKIP_RETURN_CODE 77)
  add_executable(TestSDLVideoOverlay test/TestSDLVideoOverlay.cpp sdl_window.cpp
                 sdl_utils.cpp sdl_overlay.cpp sdl_overlay_model.cpp)
  target_link_libraries(TestSDLVideoOverlay PRIVATE ${LIBS})
  set_target_properties(TestSDLVideoOverlay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLVideoOverlay COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLVideoOverlay)
  set_tests_properties(TestSDLVideoOverlay PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
  set_property(TARGET TestSDLVideoOverlay PROPERTY FOLDER "FreeRDP/Client/Test")

  add_executable(TestSDLRendererGeometry test/TestSDLRendererGeometry.cpp)
  target_link_libraries(TestSDLRendererGeometry PRIVATE freerdp-client SDL3::Headers)
  set_target_properties(TestSDLRendererGeometry PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLRendererGeometry COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRendererGeometry)
  set_property(TARGET TestSDLRendererGeometry PROPERTY FOLDER "FreeRDP/Client/Test")
  find_package(SDL3_ttf REQUIRED)
  add_executable(TestSDLWidgetText test/TestSDLWidgetText.cpp sdl_utils.cpp)
  target_link_libraries(TestSDLWidgetText PRIVATE sdl3-dialogs freerdp-client freerdp SDL3_ttf::SDL3_ttf)
  set_target_properties(TestSDLWidgetText PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLWidgetText COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLWidgetText)
  set_tests_properties(TestSDLWidgetText PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
  set_property(TARGET TestSDLWidgetText PROPERTY FOLDER "FreeRDP/Client/Test")


  set(TestSDLRailExecute_SRCS ${SRCS})
  list(REMOVE_ITEM TestSDLRailExecute_SRCS sdl_freerdp.cpp)
  add_executable(TestSDLRailExecute test/TestSDLRailExecute.cpp ${TestSDLRailExecute_SRCS})
  target_link_libraries(TestSDLRailExecute PRIVATE ${LIBS})
  if(SDL_WAYLAND_NATIVE)
    target_compile_definitions(TestSDLRailExecute PRIVATE WITH_SDL_WAYLAND_NATIVE)
  endif()
  if(SDL_X11_NATIVE)
    target_compile_definitions(TestSDLRailExecute PRIVATE WITH_SDL_X11_NATIVE)
  endif()
  if(TARGET PkgConfig::SDL_GIO)
    target_compile_definitions(TestSDLRailExecute PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLRailExecute PRIVATE PkgConfig::SDL_GIO)
  endif()
  set_target_properties(TestSDLRailExecute PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLRailExecute COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLRailExecute)
  set_tests_properties(TestSDLRailExecute PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software"
                                          SKIP_RETURN_CODE 77)

  set(TestSDLConnectionProgress_SRCS ${SRCS})
  list(REMOVE_ITEM TestSDLConnectionProgress_SRCS sdl_freerdp.cpp)
  add_executable(TestSDLConnectionProgress test/TestSDLConnectionProgress.cpp ${TestSDLConnectionProgress_SRCS})
  target_link_libraries(TestSDLConnectionProgress PRIVATE ${LIBS})
  if(SDL_WAYLAND_NATIVE)
    target_compile_definitions(TestSDLConnectionProgress PRIVATE WITH_SDL_WAYLAND_NATIVE)
  endif()
  if(SDL_X11_NATIVE)
    target_compile_definitions(TestSDLConnectionProgress PRIVATE WITH_SDL_X11_NATIVE)
  endif()
  if(TARGET PkgConfig::SDL_GIO)
    target_compile_definitions(TestSDLConnectionProgress PRIVATE WITH_SDL_GIO_TRAY)
    target_link_libraries(TestSDLConnectionProgress PRIVATE PkgConfig::SDL_GIO)
  endif()
  set_target_properties(TestSDLConnectionProgress PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLConnectionProgress COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLConnectionProgress)
  set_tests_properties(TestSDLConnectionProgress PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software"
                                          SKIP_RETURN_CODE 77)
  add_executable(TestSDLDisplayOffsets test/TestSDLDisplayOffsets.cpp)
  target_link_libraries(TestSDLDisplayOffsets PRIVATE freerdp SDL3::Headers)
  set_target_properties(TestSDLDisplayOffsets PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLDisplayOffsets COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLDisplayOffsets)
  set_property(TARGET TestSDLDisplayOffsets PROPERTY FOLDER "FreeRDP/Client/Test")

  add_executable(TestSDLClipFormatSelection test/TestSDLClipFormatSelection.cpp)
  target_link_libraries(TestSDLClipFormatSelection PRIVATE winpr)
  set_target_properties(TestSDLClipFormatSelection PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLClipFormatSelection COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLClipFormatSelection)
  set_property(TARGET TestSDLClipFormatSelection PROPERTY FOLDER "FreeRDP/Client/Test")

  add_executable(TestSDLInputMapping test/TestSDLInputMapping.cpp)
  target_link_libraries(TestSDLInputMapping PRIVATE SDL3::Headers)
  set_target_properties(TestSDLInputMapping PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestSDLInputMapping COMMAND ${TESTING_OUTPUT_DIRECTORY}/TestSDLInputMapping)
  set_property(TARGET TestSDLInputMapping PROPERTY FOLDER "FreeRDP/Client/Test")
endif()

add_subdirectory(man)
