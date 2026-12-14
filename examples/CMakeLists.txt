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

# Wire the demo's scripted visual regression into ctest so demo_full.tl runs
# automatically (no manual invocation). fixed_dt=1/120 s makes every update()
# advance exactly one virtual tick (reproducible animation phases); the test
# runs from this binary dir (where POST_BUILD copies timelines/), the script
# itself is referenced by absolute source-tree path. TIMEOUT stays under the
# ctest CLI default of 120 s used by the regression run.
if(CMAKE_TESTING_ENABLED)
    add_test(NAME demo_visual_timeline
             COMMAND mgui_demo
                     --timeline=${CMAKE_CURRENT_SOURCE_DIR}/timelines/demo_full.tl
                     --fixed-dt=0.008333)
    set_tests_properties(demo_visual_timeline PROPERTIES TIMEOUT 110)
endif()