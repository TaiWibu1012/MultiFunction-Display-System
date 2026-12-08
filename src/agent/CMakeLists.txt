cmake_minimum_required(VERSION 3.16)

project(mfds-agent VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_executable(mfds-agent
    main.cpp
    ../common/SdNotify.hpp
    ../common/SdNotify.cpp
    ../common/SystemdNotifier.hpp
    ../common/SystemdNotifier.cpp
    AtomicStateStore.hpp
    AtomicStateStore.cpp
    WeatherClient.hpp
    WeatherClient.cpp
    SysfsTelemetry.hpp
    SysfsTelemetry.cpp
)

target_include_directories(mfds-agent PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../common
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
)

target_link_libraries(mfds-agent PRIVATE
    Qt6::Core
    Qt6::Network
)

target_compile_options(mfds-agent PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

install(TARGETS mfds-agent
    RUNTIME DESTINATION bin
)
