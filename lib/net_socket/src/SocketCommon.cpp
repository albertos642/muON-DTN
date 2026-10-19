/**
 * @file SocketCommon.cpp
 * @brief Implementation of cross-platform socket helpers.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/net/SocketCommon.h>

namespace muon {
namespace net {

bool initNetworkSubsystem() {
#if defined(_WIN32)
    static bool s_initialized = false;
    if (!s_initialized) {
        WSADATA wsaData;
        int res = WSAStartup(MAKEWORD(2, 2), &wsaData);
        if (res != 0) {
            return false;
        }
        s_initialized = true;
    }
    return true;
#else
    return true;
#endif
}

bool setSocketNonBlocking(socket_handle_t sock, bool nonBlocking) {
    if (sock == MUON_INVALID_SOCKET) {
        return false;
    }
#if defined(_WIN32)
    u_long mode = nonBlocking ? 1 : 0;
    return (ioctlsocket(sock, FIONBIO, &mode) == 0);
#else
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags == -1) {
        return false;
    }
    if (nonBlocking) {
        flags |= O_NONBLOCK;
    } else {
        flags &= ~O_NONBLOCK;
    }
    return (fcntl(sock, F_SETFL, flags) != -1);
#endif
}

bool isWouldBlock() {
#if defined(_WIN32)
    int err = WSAGetLastError();
    return (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS || err == WSAEALREADY);
#else
    return (errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EALREADY);
#endif
}

} // namespace net
} // namespace muon
