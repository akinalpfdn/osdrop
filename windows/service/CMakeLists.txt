add_executable(osdrop_service
    src/driver_pipe.cpp
    src/installer.cpp
    src/launcher.cpp
    src/main.cpp
    src/monitor_server.cpp
    src/service_host.cpp
    src/vdd_devices.cpp
    src/vdd_driver.cpp
    src/vdd_settings_file.cpp)

target_compile_features(osdrop_service PRIVATE cxx_std_20)
target_compile_definitions(osdrop_service PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(osdrop_service PRIVATE
    osdrop::win_system osdrop::win_shared osdrop::warnings setupapi cfgmgr32 newdev)
set_target_properties(osdrop_service PROPERTIES
    OUTPUT_NAME OsdropService
    CXX_EXTENSIONS OFF)
