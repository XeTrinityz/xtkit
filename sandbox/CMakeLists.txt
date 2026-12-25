add_executable(xtsandbox
    main.cpp
    art.cpp
    game.cpp
    gpu.cpp
    glyphs.cpp
    items.cpp
    pages.cpp
    png.cpp
    script.cpp
)
target_link_libraries(xtsandbox PRIVATE xtkit::xtkit windowscodecs)
target_compile_options(xtsandbox PRIVATE /W4 /WX /permissive- /utf-8)
set_target_properties(xtsandbox PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")

# Stand-ins for XInput that a script can press buttons on. The 9.1.0 one calls into the 1.3 one, the way the real
# 9.1.0 calls 1.4, so a game that loads it reads every pad through two hooked functions.
foreach(name xinput1_3 xinput9_1_0)
    add_library(fake_${name} SHARED fakepad.cpp fakepad.def)
    target_compile_options(fake_${name} PRIVATE /W4 /WX /permissive- /utf-8)
    target_compile_definitions(fake_${name} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    set_target_properties(fake_${name} PROPERTIES OUTPUT_NAME ${name}
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/fake")
    add_dependencies(xtsandbox fake_${name})
endforeach()
target_compile_definitions(fake_xinput9_1_0 PRIVATE FAKEPAD_FORWARD)
