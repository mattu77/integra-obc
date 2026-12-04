// The Linux socket flags the view channel and the services use, on the other
// Unix systems (macOS): SOCK_CLOEXEC / SOCK_NONBLOCK in socket() and accept4(),
// and MSG_NOSIGNAL. obc::posix::socket() and obc::posix::accept4() take the
// Linux flags everywhere; on Linux they are the system calls themselves.
// Elsewhere the flags are applied with fcntl() and SIGPIPE is turned off on
// the socket (SO_NOSIGPIPE), so MSG_NOSIGNAL can be 0.
#pragma once

#include <climits>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#if !defined(__linux__)
#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0x10000000
#define OBC_POSIX_OWN_SOCK_FLAGS 1
#endif
#ifndef SOCK_NONBLOCK
#define SOCK_NONBLOCK 0x20000000
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef MSG_CMSG_CLOEXEC
#define MSG_CMSG_CLOEXEC 0 // the caller sets FD_CLOEXEC on what it receives
#endif
#endif

namespace obc::posix {

#if defined(__linux__) || !defined(OBC_POSIX_OWN_SOCK_FLAGS)

inline int socket(int domain, int type, int protocol)
{
    return ::socket(domain, type, protocol);
}

inline int accept4(int fd, sockaddr *addr, socklen_t *len, int flags)
{
    return ::accept4(fd, addr, len, flags);
}

#else

inline int applyFlags(int fd, int flags)
{
    if (fd < 0)
        return fd;
    if (flags & SOCK_CLOEXEC)
        ::fcntl(fd, F_SETFD, ::fcntl(fd, F_GETFD) | FD_CLOEXEC);
    if (flags & SOCK_NONBLOCK)
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    return fd;
}

inline int socket(int domain, int type, int protocol)
{
    const int flags = type & (SOCK_CLOEXEC | SOCK_NONBLOCK);
    return applyFlags(::socket(domain, type & ~(SOCK_CLOEXEC | SOCK_NONBLOCK), protocol), flags);
}

inline int accept4(int fd, sockaddr *addr, socklen_t *len, int flags)
{
    return applyFlags(::accept(fd, addr, len), flags);
}

#endif

// The soft descriptor limit up to the hard one: macOS starts processes with
// 256, too few for a server with hundreds of clients (each a socket).
inline void raiseDescriptorLimit()
{
    rlimit rl{};
    if (::getrlimit(RLIMIT_NOFILE, &rl) != 0)
        return;
    rlim_t want = rl.rlim_max;
#ifdef OPEN_MAX
    if (want > rlim_t(OPEN_MAX)) // macOS refuses more than OPEN_MAX (and RLIM_INFINITY)
        want = rlim_t(OPEN_MAX);
#endif
    if (rl.rlim_cur < want) {
        rl.rlim_cur = want;
        ::setrlimit(RLIMIT_NOFILE, &rl);
    }
}

} // namespace obc::posix
