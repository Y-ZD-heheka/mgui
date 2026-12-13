add_executable(mgui_demo demo.cpp timeline.cpp)
target_link_libraries(mgui_demo PRIVATE mgui)
target_compile_options(mgui_demo PRIVATE /W4 /EHsc /utf-8)

# Timeline scripts live next to the demo; copy them into the binary dir so
# "mgui_demo --timeline=timelines/demo_full.tl" works from there too (the
# repo-root relative path works when running from the source tree).
add_custom_command(TARGET mgui_demo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/timelines
            ${CMAKE_CURRENT_BINARY_DIR}/timelines
    COMMENT "Copying timeline scripts to examples/timelines")