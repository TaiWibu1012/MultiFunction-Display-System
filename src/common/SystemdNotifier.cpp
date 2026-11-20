#include "SystemdNotifier.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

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
    if (state.empty()) {
        return false;
    }

    const std::string socketPath = resolveSocketPath();
    if (socketPath.empty()) {
        return false;
    }

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;

    socklen_t addrLen = 0;
    if (socketPath[0] == '@') {
        // Abstract Unix socket namespace: leading NUL byte followed by name.
        const std::size_t nameLen = socketPath.size() - 1;
        if (nameLen == 0 || nameLen >= sizeof(addr.sun_path)) {
            return false;
        }
        addr.sun_path[0] = '\0';
        std::memcpy(addr.sun_path + 1, socketPath.data() + 1, nameLen);
        addrLen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + nameLen);
    } else if (socketPath[0] == '/') {
        if (socketPath.size() >= sizeof(addr.sun_path)) {
            return false;
        }
        std::memcpy(addr.sun_path, socketPath.data(), socketPath.size() + 1);
        addrLen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + socketPath.size() + 1);
    } else {
        return false;
    }

    const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return false;
    }

    ssize_t sent = -1;
    do {
        sent = ::sendto(fd,
                        state.data(),
                        state.size(),
                        MSG_NOSIGNAL,
                        reinterpret_cast<const struct sockaddr *>(&addr),
                        addrLen);
    } while (sent < 0 && errno == EINTR);

    ::close(fd);
    return sent == static_cast<ssize_t>(state.size());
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
    const char *envUsec = std::getenv("WATCHDOG_USEC");
    if (envUsec == nullptr || envUsec[0] == '\0') {
        return 0;
    }

    char *endPtr = nullptr;
    errno = 0;
    const unsigned long long val = std::strtoull(envUsec, &endPtr, 10);
    if (errno != 0 || endPtr == envUsec || *endPtr != '\0') {
        return 0;
    }
    return static_cast<std::uint64_t>(val);
}
