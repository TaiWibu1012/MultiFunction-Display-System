#ifndef MFDS_COMMON_SD_NOTIFY_HPP
#define MFDS_COMMON_SD_NOTIFY_HPP

#include <cstdint>
#include <string_view>

namespace mfds {

/**
 * @brief Non-blocking POSIX AF_UNIX SOCK_DGRAM client for systemd sd_notify.
 *
 * Supports filesystem ("/run/systemd/notify") and abstract ("@...") NOTIFY_SOCKET
 * endpoints. Safe no-op (returns false) when NOTIFY_SOCKET is unset and
 * socketPathOverride is empty.
 */
bool sdNotifySend(std::string_view state, std::string_view socketPathOverride = {});

/**
 * @brief Reads WATCHDOG_USEC from environment, respecting WATCHDOG_PID.
 *
 * Returns 0 if WATCHDOG_USEC is unset/invalid/zero or if WATCHDOG_PID is set
 * and does not match ::getpid().
 */
std::uint64_t readWatchdogIntervalUs();

} // namespace mfds

#endif // MFDS_COMMON_SD_NOTIFY_HPP
