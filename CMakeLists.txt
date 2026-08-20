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
endif()

if (WIN32)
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

  add_executable(reburn3 WIN32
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

  target_compile_features(reburn3 PRIVATE cxx_std_17)
  target_compile_definitions(reburn3 PRIVATE NOMINMAX)
  target_link_libraries(reburn3 PRIVATE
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
    target_compile_definitions(reburn3 PRIVATE UNICODE _UNICODE)
    target_compile_definitions(reburn3inject PRIVATE UNICODE _UNICODE)
  endif()
endif()
