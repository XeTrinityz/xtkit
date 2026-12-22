cmake_minimum_required(VERSION 3.28)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(xtkit VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(imgui CONFIG REQUIRED)
find_package(minhook CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(tomlplusplus CONFIG REQUIRED)

add_library(xtkit STATIC
    src/xt/entry.cpp
    src/xt/mod.cpp
    src/xt/toast.cpp
    src/xt/novus/anim.cpp
    src/xt/novus/brand.cpp
    src/xt/novus/browse.cpp
    src/xt/novus/chrome.cpp
    src/xt/novus/focus.cpp
    src/xt/novus/icons.cpp
    src/xt/novus/look.cpp
    src/xt/novus/menu.cpp
    src/xt/novus/notify.cpp
    src/xt/novus/pad.cpp
    src/xt/novus/panels/common.cpp
    src/xt/novus/prompts.cpp
    src/xt/novus/shell.cpp
    src/xt/novus/support.cpp
    src/xt/novus/theme.cpp
    src/xt/novus/widgets/containers.cpp
    src/xt/novus/widgets/controls.cpp
    src/xt/novus/widgets/modal.cpp
    src/xt/novus/widgets/primitives.cpp
    src/xt/core/guard.cpp
    src/xt/core/hooks.cpp
    src/xt/core/log.cpp
    src/xt/core/patch.cpp
    src/xt/core/paths.cpp
    src/xt/core/scan.cpp
    src/xt/core/tomlfile.cpp
    src/xt/features/browser.cpp
    src/xt/features/catalog.cpp
    src/xt/features/feature.cpp
    src/xt/features/game.cpp
    src/xt/features/settings.cpp
    src/xt/features/ticker.cpp
    src/xt/input/actions.cpp
    src/xt/input/camera.cpp
    src/xt/input/oscursor.cpp
    src/xt/input/dinput.cpp
    src/xt/input/keyboard.cpp
    src/xt/input/pad.cpp
    src/xt/input/rawinput.cpp
    src/xt/input/wndproc.cpp
    src/xt/pages/settings.cpp
    src/xt/render/dx11.cpp
    src/xt/render/dx12.cpp
    src/xt/render/host.cpp
    src/xt/render/present.cpp
    src/xt/ui/icons.cpp
    src/xt/ui/gameart.cpp
    src/xt/ui/markers.cpp
    src/xt/ui/thumbs.cpp
)
add_library(xtkit::xtkit ALIAS xtkit)

target_include_directories(xtkit PUBLIC src)
target_compile_options(xtkit PRIVATE /W4 /permissive- /utf-8 /MP $<$<CONFIG:Release>:/Zi>)
target_compile_definitions(xtkit PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_definitions(xtkit PRIVATE XTKIT_VERSION="${PROJECT_VERSION}")
target_link_libraries(xtkit PUBLIC imgui::imgui minhook::minhook nlohmann_json::nlohmann_json tomlplusplus::tomlplusplus d3d11 d3d12 dxgi dinput8 dxguid d3dcompiler)

# The fonts are compiled in as byte arrays, so a mod has no loose files to ship.
function(xtkit_embed name file)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/embedded/${name}.cpp")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -DIN=${file} -DOUT=${out} -DNAME=${name} -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
        DEPENDS "${file}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
        VERBATIM)
    target_sources(xtkit PRIVATE "${out}")
endfunction()

xtkit_embed(NovusBodyRegular "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/UI-Regular.ttf")
xtkit_embed(NovusBodyMedium "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/UI-Medium.ttf")
xtkit_embed(NovusBodySemiBold "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/UI-SemiBold.ttf")
xtkit_embed(NovusDisplayRegular "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Display-Regular.ttf")
xtkit_embed(NovusDisplayMedium "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Display-Medium.ttf")
xtkit_embed(NovusDisplaySemiBold "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Display-SemiBold.ttf")

# A dev-only loader for a mod, <target>Dev.asi. It loads plugins/<target>/dev/<target>.asi and loads it again whenever
# that file is replaced, so a change is in the running game without a restart. Call it from a dev build only. It's never
# part of a release.
function(xtkit_hotload target)
    add_library(${target}Dev MODULE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/dev/hotload/hotload.cpp")
    set_target_properties(${target}Dev PROPERTIES SUFFIX ".asi")
    target_compile_definitions(${target}Dev PRIVATE XT_HOTLOAD_ID="${target}" WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_compile_options(${target}Dev PRIVATE /W4 /WX /permissive- /utf-8)
    target_compile_features(${target}Dev PRIVATE cxx_std_20)
endfunction()

# A stand-in game to try the kit in, and the menu drawn to pictures with no window. Only built here, not when a mod
# pulls the kit in.
if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(sandbox)
    add_subdirectory(offline)
endif()
