cmake_minimum_required(VERSION 3.21)
project(SkyWalkerDiag VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network Gui Qml Quick QuickControls2 QuickDialogs2 Quick3D)
qt_standard_project_setup(REQUIRES 6.5)
include(GNUInstallDirs)

if(NOT ANDROID AND NOT IOS)
    find_package(Qt6 6.5 REQUIRED COMPONENTS SerialPort)
endif()

qt_add_executable(skywalker_diag
    src/main.cpp
    src/mcp/mcp_server.h src/mcp/mcp_server.cpp
    resources.qrc
    src/protocol/cobs.h src/protocol/cobs.cpp
    src/protocol/crc32.h src/protocol/crc32.cpp
    src/protocol/frame.h src/protocol/frame.cpp
    src/protocol/messages.h src/protocol/messages.cpp
    src/protocol/telemetry_quality.h src/protocol/telemetry_quality.cpp
    src/protocol/client.h src/protocol/client.cpp
    src/transport/transport.h
    src/transport/mock_transport.h src/transport/mock_transport.cpp
    src/transport/replay_transport.h src/transport/replay_transport.cpp
    src/transport/session.h src/transport/session.cpp
    src/model/record_format.h src/model/record_format.cpp
    src/model/quality_report.h src/model/quality_report.cpp
    src/model/recorder.h src/model/recorder.cpp
    src/model/view_config.h src/model/view_config.cpp
)

if(NOT ANDROID AND NOT IOS)
    target_sources(skywalker_diag PRIVATE
        src/transport/serial_transport.h src/transport/serial_transport.cpp)
    target_compile_definitions(skywalker_diag PRIVATE SKYWALKER_SERIAL=1)
    target_link_libraries(skywalker_diag PRIVATE Qt6::SerialPort)
elseif(ANDROID)
    target_sources(skywalker_diag PRIVATE
        src/transport/serial_transport.h src/transport/android_serial_transport.cpp)
    target_compile_definitions(skywalker_diag PRIVATE SKYWALKER_SERIAL=1)
endif()

set(qml_files
    qml/Main.qml
    qml/ConnectPage.qml
    qml/PlotPage.qml
    qml/ParamsPage.qml
    qml/RecordPage.qml
    qml/ReplayPage.qml
    qml/ChassisPage.qml
    qml/components/Theme.qml
    qml/components/Panel.qml
    qml/components/ActionButton.qml
    qml/components/Field.qml
    qml/components/Choice.qml
    qml/components/Readout.qml
    qml/components/TraceView.qml
    qml/components/TraceSettings.qml
    qml/components/PresetDialog.qml
    qml/components/ChannelTable.qml
    qml/components/EmptyState.qml
)
# Keep a single module directory for both Qt 6.5 and Qt 6.8.
foreach(qml_file IN LISTS qml_files)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/components/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(skywalker_diag
    URI SkyWalker.Diag
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES ${qml_files}
    SOURCES
        src/model/catalog_model.h src/model/catalog_model.cpp
        src/model/parameter_model.h src/model/parameter_model.cpp
        src/ui/plot_item.h src/ui/plot_item.cpp
        src/ui/chassis_geometry.h src/ui/chassis_geometry.cpp
        src/ui/app_controller.h src/ui/app_controller.cpp
)
target_include_directories(skywalker_diag PRIVATE src src/model src/ui)
target_link_libraries(skywalker_diag PRIVATE
    Qt6::Core Qt6::Network Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2 Qt6::Quick3D)
if(MSVC)
    target_compile_options(skywalker_diag PRIVATE /utf-8 /permissive-)
endif()
set_target_properties(skywalker_diag PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER org.skywalker.diag
    MACOSX_BUNDLE_BUNDLE_NAME "SkyWalker Diag"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
)

if(ANDROID)
    math(EXPR android_version_code
        "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    set_target_properties(skywalker_diag PROPERTIES
        QT_ANDROID_PACKAGE_NAME org.skywalker.diag
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_VERSION_CODE "${android_version_code}"
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 35
        QT_ANDROID_SDK_BUILD_TOOLS_REVISION 35.0.0
    )
elseif(IOS)
    set_target_properties(skywalker_diag PROPERTIES
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.skywalker.diag
    )
endif()

install(TARGETS skywalker_diag
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES README.md docs/protocol.md configs/example_view.json
    DESTINATION ${CMAKE_INSTALL_DATADIR}/skywalker_diag)
if(NOT ANDROID AND NOT IOS)
    qt_generate_deploy_qml_app_script(
        TARGET skywalker_diag
        OUTPUT_SCRIPT deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR
    )
    install(SCRIPT ${deploy_script})
endif()
