#ifndef MFDS_COMMON_SYSTEMD_NOTIFIER_HPP
#define MFDS_COMMON_SYSTEMD_NOTIFIER_HPP

#include "SdNotify.hpp"

#include <cstdint>
#include <string>
#include <string_view>

/**
 * @brief Lightweight POSIX AF_UNIX SOCK_DGRAM client for systemd sd_notify.
 *
 * Shared across mfds-agent and mfds-ui. Avoids linking against libsystemd
 * while supporting filesystem and abstract NOTIFY_SOCKET endpoints. Safe no-op
 * when NOTIFY_SOCKET is unset.
 */
class SystemdNotifier
{
public:
    explicit SystemdNotifier(std::string socketPathOverride = {});

    bool isEnabled() const;
    bool notify(std::string_view state) const;
    bool notifyReady() const;
    bool notifyWatchdog() const;
    bool notifyStopping() const;
    bool notifyStatus(std::string_view status) const;

    /**
     * @brief Reads WATCHDOG_USEC from environment (returns 0 if unset/invalid).
     */
    std::uint64_t watchdogIntervalUs() const;

private:
    std::string resolveSocketPath() const;

    std::string m_socketPathOverride;
};

#endif // MFDS_COMMON_SYSTEMD_NOTIFIER_HPP
