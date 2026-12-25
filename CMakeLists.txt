cmake_minimum_required(VERSION 3.28)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(xtkit VERSION 0.4.0 LANGUAGES CXX)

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
    src/xt/update.cpp
    src/xt/novus/anim.cpp
    src/xt/novus/brand.cpp
    src/xt/novus/browse.cpp
    src/xt/novus/chrome.cpp
    src/xt/novus/focus.cpp
    src/xt/novus/icons.cpp
    src/xt/novus/legend.cpp
    src/xt/novus/look.cpp
    src/xt/novus/menu.cpp
    src/xt/novus/mesh.cpp
    src/xt/novus/notify.cpp
    src/xt/novus/pad.cpp
    src/xt/novus/panels/common.cpp
    src/xt/novus/prompts.cpp
    src/xt/novus/shell.cpp
    src/xt/novus/stroke.cpp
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
    src/xt/features/hotkeys.cpp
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
    src/xt/render/hdr.cpp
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
target_link_libraries(xtkit PUBLIC imgui::imgui minhook::minhook nlohmann_json::nlohmann_json tomlplusplus::tomlplusplus d3d11 d3d12 dxgi dinput8 dxguid d3dcompiler winhttp)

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

# The dev-only pipe a script drives the menu through, compiled into the kit. See dev/remote.py. It's never part of a
# release, and dev/pack.py refuses a file that has it.
function(xtkit_remote)
    get_target_property(added xtkit XTKIT_HAS_REMOTE)
    if(added)
        return()
    endif()
    set_target_properties(xtkit PROPERTIES XTKIT_HAS_REMOTE TRUE)
    target_sources(xtkit PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/xt/dev/remote.cpp")
    target_compile_definitions(xtkit PRIVATE XTKIT_REMOTE)
endfunction()

# A dev-only loader for a mod, <target>Dev.asi. It loads plugins/<target>/dev/<target>.asi and loads it again whenever
# that file is replaced, so a change is in the running game without a restart. The pipe comes with it. Call it from a dev
# build only. It's never part of a release.
function(xtkit_hotload target)
    add_library(${target}Dev MODULE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/dev/hotload/hotload.cpp")
    set_target_properties(${target}Dev PROPERTIES SUFFIX ".asi")
    target_compile_definitions(${target}Dev PRIVATE XT_HOTLOAD_ID="${target}" WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_compile_options(${target}Dev PRIVATE /W4 /WX /permissive- /utf-8)
    target_compile_features(${target}Dev PRIVATE cxx_std_20)
    xtkit_remote()
endfunction()

# The Unreal layer, for a mod whose game runs on it: the object array, names, properties by name, ProcessEvent and console
# variables. ENGINE is the game's engine, like 4.27 or 5.2. LAYOUT is a header of the mod's, as the mod includes it, with
# that engine's offsets in namespace xt::unreal::off. The code is compiled into the mod, so a mod that doesn't call this
# has none of it.
function(xtkit_unreal target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "ENGINE;LAYOUT" "")
    if(NOT arg_LAYOUT OR NOT arg_ENGINE MATCHES "^([45])\\.([0-9]+)$")
        message(FATAL_ERROR "xtkit_unreal needs ENGINE, like 4.27 or 5.2, and LAYOUT, the mod's header of offsets.")
    endif()
    math(EXPR version "${CMAKE_MATCH_1} * 100 + ${CMAKE_MATCH_2}")
    set(unreal "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unreal")
    target_sources(${target} PRIVATE
        "${unreal}/xt/unreal/cvar.cpp"
        "${unreal}/xt/unreal/engine.cpp"
        "${unreal}/xt/unreal/bounds.cpp"
        "${unreal}/xt/unreal/camera.cpp"
        "${unreal}/xt/unreal/gamethread.cpp"
        "${unreal}/xt/unreal/reflect.cpp"
    )
    target_include_directories(${target} PRIVATE "${unreal}")
    target_compile_definitions(${target} PRIVATE XT_UNREAL_VERSION=${version} XT_UNREAL_LAYOUT="${arg_LAYOUT}")
endfunction()

# A dev-only program that draws the mod's own pages to pictures, <target>Shots, with no game and no window. It isn't part
# of a normal build. dev/shoot.py builds it and hands it a plan, which says what a plan looks like.
function(xtkit_shots target)
    set(kit "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    get_target_property(sources ${target} SOURCES)
    get_target_property(home ${target} SOURCE_DIR)
    list(FILTER sources INCLUDE REGEX "\\.(c|cc|cpp|cxx)$")
    set(files "")
    foreach(source IN LISTS sources)
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${home}")
        list(APPEND files "${source}")
    endforeach()
    add_executable(${target}Shots EXCLUDE_FROM_ALL ${files} "${kit}/shots/main.cpp" "${kit}/offline/picture.cpp"
        "${kit}/offline/stage.cpp" "${kit}/sandbox/png.cpp")
    target_include_directories(${target}Shots PRIVATE $<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES> "${kit}/offline" "${kit}/sandbox")
    target_compile_definitions(${target}Shots PRIVATE $<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS> XTKIT_SHOTS)
    target_compile_options(${target}Shots PRIVATE /W4 /WX /permissive- /utf-8 /MP)
    target_compile_features(${target}Shots PRIVATE cxx_std_20)
    target_link_libraries(${target}Shots PRIVATE xtkit::xtkit $<TARGET_PROPERTY:${target},LINK_LIBRARIES> windowscodecs)
endfunction()

# A mod's whole target, from the sources in its src folder: <target>.asi with the kit in it, MOD_VERSION from project(), and
# the dev tools when MOD_HOTLOAD is on, which only a dev preset does. Anything else the mod needs goes on the target after.
function(xtkit_mod target)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
    add_library(${target} MODULE ${sources})
    set_target_properties(${target} PROPERTIES SUFFIX ".asi")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(${target} PRIVATE MOD_VERSION="${PROJECT_VERSION}")
    target_compile_features(${target} PRIVATE cxx_std_20)
    # Release keeps a PDB for reading crash reports. It is never shipped.
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /utf-8 /MP $<$<CONFIG:Release>:/Zi>)
    target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
    target_link_libraries(${target} PRIVATE xtkit::xtkit)

    option(MOD_HOTLOAD "Build ${target}Dev.asi, which reloads the mod in a running game, and the other dev tools" OFF)
    if(MOD_HOTLOAD)
        xtkit_hotload(${target})
        # At the end of the mod's CMakeLists.txt, so the pictures get the sources xtkit_unreal adds after this.
        cmake_language(EVAL CODE "cmake_language(DEFER CALL xtkit_shots [[${target}]])")
    endif()
endfunction()

# A stand-in game to try the kit in, and the menu drawn to pictures with no window. Only built here, not when a mod
# pulls the kit in.
if(PROJECT_IS_TOP_LEVEL)
    xtkit_remote()
    add_subdirectory(sandbox)
    add_subdirectory(offline)
    enable_testing()
    add_subdirectory(tests)
endif()
