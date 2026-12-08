#include "SystemdNotifier.hpp"

#include <cstdlib>
#include <utility>

SystemdNotifier::SystemdNotifier(std::string socketPathOverride)
    : m_socketPathOverride(std::move(socketPathOverride))
{
}

std::string SystemdNotifier::resolveSocketPath() const
{
    if (!m_socketPathOverride.empty()) {
        return m_socketPathOverride;
    }

    const char *envPath = std::getenv("NOTIFY_SOCKET");
    if (envPath == nullptr || envPath[0] == '\0') {
        return {};
    }
    return std::string(envPath);
}

bool SystemdNotifier::isEnabled() const
{
    return !resolveSocketPath().empty();
}

bool SystemdNotifier::notify(std::string_view state) const
{
    return mfds::sdNotifySend(state, m_socketPathOverride);
}

bool SystemdNotifier::notifyReady() const
{
    return notify("READY=1");
}

bool SystemdNotifier::notifyWatchdog() const
{
    return notify("WATCHDOG=1");
}

bool SystemdNotifier::notifyStopping() const
{
    return notify("STOPPING=1");
}

bool SystemdNotifier::notifyStatus(std::string_view status) const
{
    std::string payload("STATUS=");
    payload.append(status);
    return notify(payload);
}

std::uint64_t SystemdNotifier::watchdogIntervalUs() const
{
    return mfds::readWatchdogIntervalUs();
}
