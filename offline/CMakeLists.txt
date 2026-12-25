# The sample pages are the sandbox's own, so a row added there shows up in both.
add_executable(xtoffline
    bench.cpp
    browsers.cpp
    hdr.cpp
    hotkeys.cpp
    icons.cpp
    input.cpp
    main.cpp
    markers.cpp
    menu.cpp
    pad.cpp
    picture.cpp
    stage.cpp
    toasts.cpp
    ../sandbox/art.cpp
    ../sandbox/game.cpp
    ../sandbox/glyphs.cpp
    ../sandbox/items.cpp
    ../sandbox/pages.cpp
    ../sandbox/png.cpp
)
target_include_directories(xtoffline PRIVATE ../sandbox)
target_link_libraries(xtoffline PRIVATE xtkit::xtkit windowscodecs winmm)
target_compile_options(xtoffline PRIVATE /W4 /WX /permissive- /utf-8)
set_target_properties(xtoffline PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
