# Platform-independent pieces of the Windows build (names, protocols, mappings), kept free of
# Windows headers so they can be unit tested and linted on every host.
add_library(osdrop_win_shared STATIC
    src/absolute.cpp
    src/chords.cpp
    src/clipboard_sync.cpp
    src/clipboard_text.cpp
    src/corners.cpp
    src/display_layout.cpp
    src/drag_files.cpp
    src/driver_settings.cpp
    src/forwarder.cpp
    src/group_engine.cpp
    src/h264_stream.cpp
    src/hook_timings.cpp
    src/injection.cpp
    src/input_protocol.cpp
    src/input_session.cpp
    src/key_codes.cpp
    src/monitor_keeper.cpp
    src/monitor_protocol.cpp
    src/network_drag.cpp
    src/product_names.cpp
    src/refusal_tally.cpp
    src/report_queue.cpp
    src/screens.cpp
    src/sent_files.cpp
    src/txt_mapping.cpp
    src/wheel.cpp
    src/window_borrow.cpp
    src/window_sharing.cpp
    src/window_sizing.cpp
    src/window_stage.cpp
    src/window_view.cpp)
add_library(osdrop::win_shared ALIAS osdrop_win_shared)

target_include_directories(osdrop_win_shared PUBLIC include)
target_compile_features(osdrop_win_shared PUBLIC cxx_std_20)
set_target_properties(osdrop_win_shared PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(osdrop_win_shared PUBLIC osdrop::core PRIVATE osdrop::warnings)

if(OSDROP_CORE_BUILD_TESTS)
    add_executable(osdrop_win_shared_tests
        tests/absolute_test.cpp
        tests/chords_test.cpp
        tests/clipboard_sync_test.cpp
        tests/clipboard_text_test.cpp
        tests/corners_test.cpp
        tests/cursor_reload_test.cpp
        tests/display_layout_test.cpp
        tests/drag_files_test.cpp
        tests/driver_settings_test.cpp
        tests/forwarder_test.cpp
        tests/frame_pacer_test.cpp
        tests/group_engine_test.cpp
        tests/h264_stream_test.cpp
        tests/injection_test.cpp
        tests/input_hook_parts_test.cpp
        tests/input_protocol_test.cpp
        tests/input_session_test.cpp
        tests/key_codes_test.cpp
        tests/monitor_keeper_test.cpp
        tests/monitor_protocol_test.cpp
        tests/network_drag_test.cpp
        tests/product_names_test.cpp
        tests/refusal_tally_test.cpp
        tests/screens_test.cpp
        tests/sent_files_test.cpp
        tests/txt_mapping_test.cpp
        tests/wheel_test.cpp
        tests/window_borrow_test.cpp
        tests/window_sharing_test.cpp
        tests/window_sizing_test.cpp
        tests/window_stage_test.cpp
        tests/window_view_test.cpp)
    target_link_libraries(osdrop_win_shared_tests PRIVATE osdrop::win_shared osdrop::warnings GTest::gtest_main)
    set_target_properties(osdrop_win_shared_tests PROPERTIES CXX_EXTENSIONS OFF)
    include(GoogleTest)
    gtest_discover_tests(osdrop_win_shared_tests DISCOVERY_MODE PRE_TEST)
endif()
