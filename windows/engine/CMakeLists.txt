add_library(osdrop_engine SHARED
    src/capi/engine_capi.cpp
    src/clipboard/wic_images.cpp
    src/clipboard/win_clipboard.cpp
    src/discovery/dns_sd_discovery.cpp
    src/drag/drag_bridge.cpp
    src/drag/drag_starter.cpp
    src/drag/edge_targets.cpp
    src/drag/loopback.cpp
    src/input/input_bridge.cpp
    src/screens/monitors.cpp
    src/sharing/app_windows.cpp
    src/sharing/backdrop.cpp
    src/sharing/monitor_staging.cpp
    src/sharing/sharing_host.cpp
    src/sharing/stage_display.cpp
    src/shown/picture_window.cpp
    src/shown/window_host.cpp
    src/store/dpapi_store.cpp
    src/video/mf_h264_decoder.cpp
    src/video/mf_h264_encoder.cpp
    src/video/nv12_converter.cpp
    src/video/picture_thread.cpp
    src/video/stage_capture.cpp)

target_include_directories(osdrop_engine
    PUBLIC include
    PRIVATE src)
target_compile_features(osdrop_engine PRIVATE cxx_std_20)
target_compile_definitions(osdrop_engine PRIVATE OSDROP_ENGINE_BUILDING UNICODE _UNICODE NOMINMAX
    WIN32_LEAN_AND_MEAN)
target_link_libraries(osdrop_engine
    PRIVATE osdrop::core osdrop::win_shared osdrop::win_system osdrop::warnings
        bcrypt crypt32 d2d1 d3d11 dnsapi dwmapi dxgi dxguid gdi32 imm32 mfplat mfuuid ole32 shcore shell32
        propsys strmiids user32 uuid version windowscodecs winmm wmcodecdspuuid)
set_target_properties(osdrop_engine PROPERTIES
    OUTPUT_NAME OsdropEngine
    CXX_EXTENSIONS OFF)
