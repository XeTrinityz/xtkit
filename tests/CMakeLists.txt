add_executable(scan_test scan.cpp)
target_link_libraries(scan_test PRIVATE xtkit::xtkit)
target_compile_options(scan_test PRIVATE /W4 /WX /permissive- /utf-8)
add_test(NAME scan COMMAND scan_test)
