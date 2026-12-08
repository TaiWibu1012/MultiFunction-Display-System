#include "SdNotify.hpp"

#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

namespace mfds {

bool sdNotifySend(std::string_view state, std::string_view socketPathOverride)
{
    if (state.empty()) {
        return false;
    }

    std::string_view socketPath = socketPathOverride;
    if (socketPath.empty()) {
        const char *envPath = std::getenv("NOTIFY_SOCKET");
        if (envPath == nullptr || envPath[0] == '\0') {
            return false;
        }
        socketPath = envPath;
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
        std::memcpy(addr.sun_path, socketPath.data(), socketPath.size());
        addr.sun_path[socketPath.size()] = '\0';
        addrLen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + socketPath.size() + 1);
    } else {
        return false;
    }

    const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return false;
    }

    ssize_t sent = -1;
    do {
        sent = ::sendto(fd,
                        state.data(),
                        state.size(),
                        MSG_NOSIGNAL | MSG_DONTWAIT,
                        reinterpret_cast<const struct sockaddr *>(&addr),
                        addrLen);
    } while (sent < 0 && errno == EINTR);

    ::close(fd);
    return sent == static_cast<ssize_t>(state.size());
}

std::uint64_t readWatchdogIntervalUs()
{
    const char *envPid = std::getenv("WATCHDOG_PID");
    if (envPid != nullptr && envPid[0] != '\0') {
        if (!std::isdigit(static_cast<unsigned char>(envPid[0]))) {
            return 0;
        }
        char *pidEnd = nullptr;
        errno = 0;
        const long long pidVal = std::strtoll(envPid, &pidEnd, 10);
        if (errno != 0 || pidEnd == envPid || *pidEnd != '\0' || pidVal <= 0) {
            return 0;
        }
        if (static_cast<pid_t>(pidVal) != ::getpid()) {
            return 0;
        }
    }

    const char *envUsec = std::getenv("WATCHDOG_USEC");
    if (envUsec == nullptr || envUsec[0] == '\0') {
        return 0;
    }
    if (!std::isdigit(static_cast<unsigned char>(envUsec[0]))) {
        return 0;
    }

    char *endPtr = nullptr;
    errno = 0;
    const unsigned long long val = std::strtoull(envUsec, &endPtr, 10);
    if (errno != 0 || endPtr == envUsec || *endPtr != '\0' || val == 0ULL) {
        return 0;
    }
    return static_cast<std::uint64_t>(val);
}

} // namespace mfds
