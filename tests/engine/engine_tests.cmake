# Engine tests, shared by the full build and the engine-only build.
set(SAYLINE_TEST_TIMEOUT 600 CACHE STRING "Time limit of a language model test (sanitized builds need more)")
add_executable(engine-units-test ${CMAKE_CURRENT_LIST_DIR}/units_test.cpp)
target_link_libraries(engine-units-test PRIVATE sayline-engine)
add_executable(engine-model-test ${CMAKE_CURRENT_LIST_DIR}/model_test.cpp)
target_link_libraries(engine-model-test PRIVATE sayline-engine)
set_target_properties(engine-units-test engine-model-test PROPERTIES AUTOMOC OFF)

add_test(NAME engine-units COMMAND engine-units-test)
set_tests_properties(engine-units PROPERTIES TIMEOUT 60 LABELS engine)
foreach(suite invariant incremental revisions edges sessions determinism long listed quality commands fulllist
        random heardlisted unused listitems listformat corrected numbers listend
        context listbreaks soundalikes)
    add_test(NAME engine-model-${suite} COMMAND engine-model-test ${suite})
    # Each uses two model threads; do not oversubscribe small CI machines.
    set_tests_properties(engine-model-${suite} PROPERTIES TIMEOUT ${SAYLINE_TEST_TIMEOUT} SKIP_RETURN_CODE 77
        PROCESSORS 2 LABELS "engine;model")
endforeach()
# The long one starts first and overlaps the others.
set_tests_properties(engine-model-long PROPERTIES PROCESSORS 4 COST 1000)
