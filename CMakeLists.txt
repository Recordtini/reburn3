cmake_minimum_required(VERSION 3.20)

project(reburn LANGUAGES CXX)

include(CTest)

# On MinGW, "lib" will get prepended to libraries which will break our DLL
# injection filename.
set(CMAKE_SHARED_LIBRARY_PREFIX "")
set(CMAKE_STATIC_LIBRARY_PREFIX "")
set(CMAKE_IMPORT_LIBRARY_PREFIX "")

option(REBURN_UNICODE "Enable Unicode on Windows" ON)
option(
  REBURN_BUILD_LEGACY_CXBX
  "Build the superseded Cxbx launcher and native-movie experiment"
  OFF
)
option(
  REBURN_REPLACE_GRAPHICS_MANAGER
  "Enable the experimental RenderWare graphics-manager replacement"
  OFF
)

add_library(reburn_core STATIC
  src/core/assets/asset_error.cpp
  src/core/assets/asset_path.cpp
  src/core/assets/asset_catalog.cpp
  src/core/display/display_config.cpp
  src/core/game_install.cpp
  src/core/movies/xmv.cpp
  src/core/movies/movie_catalog.cpp
  src/core/time/frame_pacer.cpp
  src/xbe/xbe_image.cpp
  src/original/burnout3_kernel_manifest.cpp
  src/original/burnout3_renderware_profile.cpp
  src/render/im2d.cpp
  src/render/frame.cpp
)

target_compile_features(reburn_core PUBLIC cxx_std_17)
target_include_directories(reburn_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

if (MSVC)
  target_compile_options(reburn_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(reburn_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(reburn3_inspect
  src/tools/reburn3_inspect.cpp
)
set_target_properties(reburn3_inspect PROPERTIES OUTPUT_NAME "reburn3-inspect")
target_compile_features(reburn3_inspect PRIVATE cxx_std_17)
target_link_libraries(reburn3_inspect PRIVATE reburn_core)

if (BUILD_TESTING)
  add_executable(reburn_im2d_tests src/render/im2d_tests.cpp)
  target_link_libraries(reburn_im2d_tests PRIVATE reburn_core)
  add_test(NAME reburn_im2d COMMAND reburn_im2d_tests)
  add_executable(reburn_asset_core_tests
    src/core/assets/asset_core_tests.cpp
  )
  target_compile_features(reburn_asset_core_tests PRIVATE cxx_std_17)
  target_link_libraries(reburn_asset_core_tests PRIVATE reburn_core)
  add_test(NAME reburn_asset_core COMMAND reburn_asset_core_tests)

  add_executable(reburn_movie_core_tests
    src/core/movies/movie_core_tests.cpp
  )
  target_compile_features(reburn_movie_core_tests PRIVATE cxx_std_17)
  target_link_libraries(reburn_movie_core_tests PRIVATE reburn_core)
  add_test(NAME reburn_movie_core COMMAND reburn_movie_core_tests)

  add_executable(reburn_display_timing_tests
    src/core/display/display_config_tests.cpp
  )
  target_compile_features(reburn_display_timing_tests PRIVATE cxx_std_17)
  target_link_libraries(reburn_display_timing_tests PRIVATE reburn_core)
  add_test(NAME reburn_display_timing COMMAND reburn_display_timing_tests)

  add_executable(reburn_xbe_core_tests
    src/xbe/xbe_image_tests.cpp
  )
  target_compile_features(reburn_xbe_core_tests PRIVATE cxx_std_17)
  target_link_libraries(reburn_xbe_core_tests PRIVATE reburn_core)
  add_test(NAME reburn_xbe_core COMMAND reburn_xbe_core_tests)

  add_executable(reburn_kernel_manifest_tests
    src/original/burnout3_kernel_manifest_tests.cpp)
  target_link_libraries(reburn_kernel_manifest_tests PRIVATE reburn_core)
  add_test(NAME reburn_kernel_manifest COMMAND reburn_kernel_manifest_tests)

  add_executable(reburn_renderware_profile_tests
    src/original/burnout3_renderware_profile_tests.cpp)
  target_link_libraries(reburn_renderware_profile_tests PRIVATE reburn_core)
  add_test(NAME reburn_renderware_profile COMMAND reburn_renderware_profile_tests)
endif()

if (WIN32)
  add_library(reburn_d3d11 STATIC src/render/d3d11_offscreen.cpp)
  target_link_libraries(reburn_d3d11 PUBLIC reburn_core PRIVATE d3d11 d3dcompiler)
  target_compile_definitions(reburn_d3d11 PRIVATE NOMINMAX)
  if (MSVC)
    target_compile_options(reburn_d3d11 PRIVATE /W4 /permissive-)
  endif()
  if (BUILD_TESTING)
    add_executable(reburn_d3d11_tests src/render/d3d11_tests.cpp)
    target_link_libraries(reburn_d3d11_tests PRIVATE reburn_d3d11)
    add_test(NAME reburn_d3d11_pixels COMMAND reburn_d3d11_tests)
  endif()
  if (MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_executable(reburn3_loader
      src/original/original_loader_win32.cpp
    )
    set_target_properties(reburn3_loader PROPERTIES OUTPUT_NAME "reburn3")
    target_compile_features(reburn3_loader PRIVATE cxx_std_17)
    target_compile_definitions(reburn3_loader PRIVATE NOMINMAX)
    target_compile_options(reburn3_loader PRIVATE /GS- /sdl-)
    target_link_libraries(reburn3_loader PRIVATE kernel32)

    # Windows must reserve the original Xbox address space before it installs
    # process-wide NLS mappings in that range. This deliberately tiny loader
    # owns 0x00010000 and a 128 MiB uninitialized placeholder, then transfers
    # control to the high-address host DLL. The host never returns after it
    # maps the XBE over this image.
    target_link_options(reburn3_loader PRIVATE
      /BASE:0x10000
      /FIXED
      /DYNAMICBASE:NO
      /LARGEADDRESSAWARE
      /NODEFAULTLIB
      /ENTRY:ReburnRawMain
      /STACK:65536,65536
      /SUBSYSTEM:CONSOLE
      /MERGE:.text=.zcode
      /MERGE:.rdata=.zmeta
      /SECTION:.zmeta,R
      /DEBUG:NONE
    )

    add_library(reburn3_host SHARED
      src/original/guest_image_win32.cpp
      src/original/guest_image_win32.h
      src/original/guest_header_switch_win32.cpp
      src/original/guest_header_switch_win32.h
      src/original/kernel_thunks_win32.cpp
      src/original/kernel_thunks_win32.h
      src/original/reburn3_original_main.cpp
      src/original/reburn3host.def
    )
    set_target_properties(reburn3_host PROPERTIES OUTPUT_NAME "reburn3host")
    add_dependencies(reburn3_loader reburn3_host)
    target_compile_features(reburn3_host PRIVATE cxx_std_17)
    target_compile_definitions(reburn3_host PRIVATE NOMINMAX)
    target_compile_options(reburn3_host PRIVATE /W4 /permissive-)
    target_link_libraries(reburn3_host PRIVATE
      reburn_core
      comdlg32
      shell32
    )

    # Keep all host code and state outside the low image that the original XBE
    # replaces, and fail instead of relocating into guest memory.
    target_link_options(reburn3_host PRIVATE
      /BASE:0x10000000
      /DYNAMICBASE:NO
      /FIXED
    )

    if (BUILD_TESTING)
      add_executable(reburn_guest_header_switch_tests
        src/original/guest_header_switch_win32.cpp
        src/original/guest_header_switch_win32.h
        src/original/guest_header_switch_tests.cpp
      )
      target_compile_features(
        reburn_guest_header_switch_tests PRIVATE cxx_std_17)
      target_compile_options(
        reburn_guest_header_switch_tests PRIVATE /W4 /permissive-)
      add_test(
        NAME reburn_guest_header_switch
        COMMAND reburn_guest_header_switch_tests)

      add_executable(reburn_kernel_boundary_tests
        src/original/kernel_boundary_tests.cpp
        src/original/kernel_thunks_win32.cpp
        src/original/guest_header_switch_win32.cpp)
      target_compile_definitions(reburn_kernel_boundary_tests PRIVATE NOMINMAX)
      target_compile_options(reburn_kernel_boundary_tests PRIVATE /W4 /permissive-)
      target_link_libraries(reburn_kernel_boundary_tests PRIVATE reburn_core)
      add_test(NAME reburn_kernel_boundary COMMAND reburn_kernel_boundary_tests)
    endif()
  else()
    message(STATUS
      "reburn3 original-code target requires a 32-bit MSVC configuration")
  endif()

  if (REBURN_BUILD_LEGACY_CXBX)
  add_library(reburn_movie_host STATIC
    src/movies/ffmpeg_process_decoder.cpp
    src/movies/ffmpeg_process_decoder.h
    src/movies/movie_host.cpp
    src/movies/movie_host.h
    src/movies/movie_overlay.cpp
    src/movies/movie_overlay.h
    src/movies/movie_protocol.h
  )
  target_compile_features(reburn_movie_host PUBLIC cxx_std_17)
  target_compile_definitions(reburn_movie_host PUBLIC NOMINMAX)
  target_include_directories(reburn_movie_host PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_link_libraries(reburn_movie_host PUBLIC reburn_core)

  add_executable(reburn3_movie_probe
    src/tools/reburn3_movie_probe.cpp
  )
  set_target_properties(
    reburn3_movie_probe PROPERTIES OUTPUT_NAME "reburn3-movie-probe")
  target_compile_features(reburn3_movie_probe PRIVATE cxx_std_17)
  target_link_libraries(reburn3_movie_probe PRIVATE reburn_movie_host)

  add_executable(reburn3_legacy WIN32
    src/define.cpp
    src/main.cpp
    src/res/res.rc
    src/wndproc.cpp
    src/wndproc.h

    src/cxbx/cxbxbinding.cpp
    src/cxbx/cxbxbinding.h
    src/game/launch_preflight.cpp
    src/game/launch_preflight.h
    src/game/xbe_profile.cpp
    src/game/xbe_profile.h
  )

  set_target_properties(reburn3_legacy PROPERTIES OUTPUT_NAME "reburn3-cxbx")
  target_compile_features(reburn3_legacy PRIVATE cxx_std_17)
  target_compile_definitions(reburn3_legacy PRIVATE NOMINMAX)
  target_link_libraries(reburn3_legacy PRIVATE
    reburn_core
    reburn_movie_host
    bcrypt
    shlwapi
  )

  add_library(reburn3inject SHARED
    src/define.cpp
    src/dllmain.cpp
    src/inject.cpp
    src/patch.cpp
    src/reburn3inject.def
    src/game/movie_hooks_x86.cpp
    src/game/movie_hooks_x86.h
    src/game/movie_redirect.cpp
    src/game/movie_redirect.h
  )

  target_compile_features(reburn3inject PRIVATE cxx_std_17)
  target_compile_definitions(reburn3inject PRIVATE NOMINMAX)

  if (REBURN_REPLACE_GRAPHICS_MANAGER)
    target_sources(reburn3inject PRIVATE
      src/game/cb3graphicsmanager.cpp
    )

    target_compile_definitions(reburn3inject PRIVATE
      REBURN_REPLACE_GRAPHICS_MANAGER=1
    )

    target_include_directories(reburn3inject PRIVATE
      "${CMAKE_SOURCE_DIR}/thirdparty/d3d8/include"
      "${CMAKE_SOURCE_DIR}/thirdparty/rw/include/d3d8"
    )

    target_link_directories(reburn3inject PRIVATE
      "${CMAKE_SOURCE_DIR}/thirdparty/d3d8/lib"
      $<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/thirdparty/rw/lib/d3d8/debug>
      $<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/thirdparty/rw/lib/d3d8/release>
      $<$<CONFIG:RelWithDebInfo>:${CMAKE_SOURCE_DIR}/thirdparty/rw/lib/d3d8/release>
    )

    target_link_libraries(reburn3inject PRIVATE
      d3d8
      rwcore
      rtfsyst
      legacy_stdio_definitions
    )
  else()
    target_compile_definitions(reburn3inject PRIVATE
      REBURN_REPLACE_GRAPHICS_MANAGER=0
    )
  endif()

  if (MSVC AND REBURN_REPLACE_GRAPHICS_MANAGER)
    # The bundled DirectX 8 SDK contains a Windows XP-era basetsd.h. Modern
    # winnt.h must see the matching Windows SDK header first.
    get_filename_component(
      REBURN_WINDOWS_KITS_ROOT
      "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]"
      ABSOLUTE
    )
    set(REBURN_WINDOWS_SDK_SHARED
        "${REBURN_WINDOWS_KITS_ROOT}/Include/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/shared")
    if (NOT EXISTS "${REBURN_WINDOWS_SDK_SHARED}/basetsd.h")
      message(FATAL_ERROR "Could not locate the Windows SDK shared headers")
    endif()
    target_include_directories(reburn3inject BEFORE PRIVATE
      "${REBURN_WINDOWS_SDK_SHARED}"
    )
  endif()

  if (REBURN_UNICODE)
    target_compile_definitions(reburn3_legacy PRIVATE UNICODE _UNICODE)
    target_compile_definitions(reburn3inject PRIVATE UNICODE _UNICODE)
  endif()
  endif()
endif()
