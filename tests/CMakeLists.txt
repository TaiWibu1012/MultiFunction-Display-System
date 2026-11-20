cmake_minimum_required(VERSION 3.16)
project(mfds_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
enable_testing()

find_package(Threads REQUIRED)
find_package(Qt6 COMPONENTS Core QUIET)

set(MFDS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# 1. Pure POSIX C++17 test for src/common/SystemdNotifier (real AF_UNIX SOCK_DGRAM)
add_executable(test_systemd_notifier
    test_systemd_notifier.cpp
    "${MFDS_ROOT}/src/common/SystemdNotifier.cpp"
)
target_include_directories(test_systemd_notifier PRIVATE "${MFDS_ROOT}/src/common")
target_compile_options(test_systemd_notifier PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME systemd_notifier_agent COMMAND test_systemd_notifier)

# 2-5. Qt6::Core host tests for real AtomicStateStore, UI SystemdNotifier, DataManager, SysfsTelemetry
if(Qt6_FOUND)
    message(STATUS "Qt6::Core found (${Qt6_VERSION}) - building 4 real Qt6 host unit tests (5 total)")

    add_executable(test_atomic_state_store
        test_atomic_state_store.cpp
        "${MFDS_ROOT}/src/agent/AtomicStateStore.cpp"
    )
    target_include_directories(test_atomic_state_store PRIVATE "${MFDS_ROOT}/src/agent")
    target_link_libraries(test_atomic_state_store PRIVATE Qt6::Core)
    target_compile_options(test_atomic_state_store PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME atomic_state_store COMMAND test_atomic_state_store)

    add_executable(test_watchdog_supervisor
        test_watchdog_supervisor.cpp
        "${MFDS_ROOT}/src/ui/SystemdNotifier.cpp"
        "${MFDS_ROOT}/src/ui/SystemdNotifier.hpp"
    )
    set_target_properties(test_watchdog_supervisor PROPERTIES AUTOMOC ON)
    target_include_directories(test_watchdog_supervisor PRIVATE "${MFDS_ROOT}/src/ui")
    target_link_libraries(test_watchdog_supervisor PRIVATE Qt6::Core Threads::Threads)
    target_compile_options(test_watchdog_supervisor PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME watchdog_supervisor_ui COMMAND test_watchdog_supervisor)

    add_executable(test_data_manager
        test_data_manager.cpp
        "${MFDS_ROOT}/src/ui/DataManager.cpp"
        "${MFDS_ROOT}/src/ui/DataManager.hpp"
    )
    set_target_properties(test_data_manager PROPERTIES AUTOMOC ON)
    target_include_directories(test_data_manager PRIVATE "${MFDS_ROOT}/src/ui")
    target_link_libraries(test_data_manager PRIVATE Qt6::Core)
    target_compile_options(test_data_manager PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME data_manager_ui COMMAND test_data_manager)

    add_executable(test_sysfs_telemetry
        test_sysfs_telemetry.cpp
        "${MFDS_ROOT}/src/agent/SysfsTelemetry.cpp"
        "${MFDS_ROOT}/src/agent/SysfsTelemetry.hpp"
    )
    set_target_properties(test_sysfs_telemetry PROPERTIES AUTOMOC ON)
    target_include_directories(test_sysfs_telemetry PRIVATE
        "${MFDS_ROOT}/src/agent"
        "${MFDS_ROOT}/include"
    )
    target_link_libraries(test_sysfs_telemetry PRIVATE Qt6::Core)
    target_compile_options(test_sysfs_telemetry PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME sysfs_telemetry_agent COMMAND test_sysfs_telemetry)
else()
    message(WARNING "Qt6::Core not found on host - skipping Qt6-dependent unit tests")
endif()
