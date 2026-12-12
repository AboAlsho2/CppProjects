#ifndef RPC_NET_HPP
#define RPC_NET_HPP

#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
constexpr socket_t kInvalidSocket = INVALID_SOCKET;
#else
using socket_t = int;
constexpr socket_t kInvalidSocket = -1;
#endif

// Thin, platform-neutral wrapper over the TCP socket calls used by the server.
// Windows goes through Winsock2; POSIX systems go through the BSD socket API.
// Keeping every platform call in this one file lets the rest of the server stay
// plain C++ and lets the project build and be tested on Linux as well as Windows.
namespace net {

bool startup();   // WSAStartup on Windows, no-op elsewhere
void cleanup();   // WSACleanup on Windows, no-op elsewhere

// Creates a listening TCP socket bound to bind_address:port.
// Returns kInvalidSocket on failure and fills error.
socket_t listen_on(const std::string& bind_address, std::uint16_t port, std::string& error);

// Blocks until a client connects. Returns the client socket, or kInvalidSocket
// on failure. peer is filled with "ip:port" of the remote end.
socket_t accept_client(socket_t listen_socket, std::string& peer, std::string& error);

// Returns true when the socket is readable (a pending connection or data) or
// has an error to report. Used so the accept loop can wake up periodically and
// notice a shutdown request instead of blocking forever.
bool wait_readable(socket_t socket, int timeout_ms);

// Writes the whole buffer. Returns true only if every byte was sent.
bool send_all(socket_t socket, const std::string& data);

// Reads up to length bytes. Returns the byte count, 0 when the peer closed the
// connection, or -1 on error.
int recv_some(socket_t socket, char* buffer, int length);

// Port the socket is actually bound to (useful when the caller asked for port 0).
std::uint16_t local_port(socket_t socket);

void shutdown_socket(socket_t socket);  // wakes a blocked recv() on the other side
void close_socket(socket_t socket);

std::string last_error();

}  // namespace net

#endif  // RPC_NET_HPP
