cmake_minimum_required(VERSION 3.16)

project(mfds-ui VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Quick Qml)

qt_standard_project_setup()
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 OLD)

qt_add_executable(mfds-ui
    main.cpp
    DataManager.hpp
    DataManager.cpp
    SystemdNotifier.hpp
    SystemdNotifier.cpp
)

qt_add_qml_module(mfds-ui
    URI MultiFunctionDisplay
    VERSION 1.0
    RESOURCE_PREFIX "/qt/qml"
    QML_FILES
        Main.qml
        components/ClockWidget.qml
        components/NewsBanner.qml
    RESOURCES
        assets/fonts/BeVietnamPro-Regular.ttf
        assets/fonts/BeVietnamPro-SemiBold.ttf
        assets/fonts/BeVietnamPro-Bold.ttf
        assets/full_size_logo_fce.png
)

target_link_libraries(mfds-ui PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::Qml
)

target_compile_options(mfds-ui PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

include(GNUInstallDirs)
install(TARGETS mfds-ui
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
