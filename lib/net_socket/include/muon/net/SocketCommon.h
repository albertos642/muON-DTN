/**
 * @file SocketCommon.h
 * @brief Cross-platform BSD/Winsock socket definitions and helper utilities.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_NET_SOCKET_COMMON_H
#define MUON_NET_SOCKET_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
typedef SOCKET socket_handle_t;
#define MUON_INVALID_SOCKET INVALID_SOCKET
#define MUON_SOCKET_ERROR   SOCKET_ERROR
#elif defined(ESP_PLATFORM) || defined(__linux__) || defined(__APPLE__) || defined(__unix__) || defined(TARGET_NATIVE)
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <netdb.h>
#include <errno.h>
typedef int socket_handle_t;
#define MUON_INVALID_SOCKET (-1)
#define MUON_SOCKET_ERROR   (-1)
#else
typedef int socket_handle_t;
#define MUON_INVALID_SOCKET (-1)
#define MUON_SOCKET_ERROR   (-1)
#endif

inline void closeSocketHandle(socket_handle_t sock) {
    if (sock != MUON_INVALID_SOCKET) {
#if defined(_WIN32)
        closesocket(sock);
#else
        ::close(sock);
#endif
    }
}

namespace muon {
namespace net {

/**
 * @brief Initializes underlying network stack (e.g. WSAStartup on Windows, no-op on LwIP/POSIX).
 */
bool initNetworkSubsystem();

/**
 * @brief Sets socket non-blocking or blocking.
 */
bool setSocketNonBlocking(socket_handle_t sock, bool nonBlocking);

/**
 * @brief Checks if socket error indicates "would block" / "in progress" (EWOULDBLOCK, EAGAIN, EINPROGRESS).
 */
bool isWouldBlock();

} // namespace net
} // namespace muon

#endif // MUON_NET_SOCKET_COMMON_H
