#include "net.hpp"

#include <cstring>

#ifndef _WIN32
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace net {
namespace {

#ifdef _WIN32
std::string error_text(int code) { return "Winsock error " + std::to_string(code); }
#else
std::string error_text(int code) { return std::strerror(code); }
#endif

int last_error_code() {
#ifdef _WIN32
  return WSAGetLastError();
#else
  return errno;
#endif
}

bool was_interrupted(int code) {
#ifdef _WIN32
  return code == WSAEINTR;
#else
  return code == EINTR;
#endif
}

}  // namespace

bool startup() {
#ifdef _WIN32
  WSADATA data;
  return WSAStartup(MAKEWORD(2, 2), &data) == 0;
#else
  return true;
#endif
}

void cleanup() {
#ifdef _WIN32
  WSACleanup();
#endif
}

std::string last_error() { return error_text(last_error_code()); }

socket_t listen_on(const std::string& bind_address, std::uint16_t port, std::string& error) {
  addrinfo hints{};
  hints.ai_family = AF_INET;        // IPv4, the same family the original project used
  hints.ai_socktype = SOCK_STREAM;  // TCP
  hints.ai_flags = AI_PASSIVE;      // we are the server

  addrinfo* results = nullptr;
  const std::string port_text = std::to_string(port);
  const char* host = bind_address.empty() ? nullptr : bind_address.c_str();
  const int resolved = getaddrinfo(host, port_text.c_str(), &hints, &results);
  if (resolved != 0) {
    error = "cannot resolve bind address '" + bind_address + "': " +
#ifdef _WIN32
            std::to_string(resolved);
#else
            gai_strerror(resolved);
#endif
    return kInvalidSocket;
  }

  socket_t listening = kInvalidSocket;
  for (addrinfo* candidate = results; candidate != nullptr; candidate = candidate->ai_next) {
    listening = ::socket(candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
    if (listening == kInvalidSocket) {
      continue;
    }

    int reuse = 1;
    setsockopt(listening, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    if (::bind(listening, candidate->ai_addr, static_cast<int>(candidate->ai_addrlen)) != 0) {
      error = "cannot bind to " + bind_address + ":" + port_text + ": " + last_error();
      close_socket(listening);
      listening = kInvalidSocket;
      continue;
    }
    break;
  }

  freeaddrinfo(results);

  if (listening == kInvalidSocket) {
    if (error.empty()) {
      error = "cannot create listening socket: " + last_error();
    }
    return kInvalidSocket;
  }

  // Backlog: how many fully established connections the OS may queue before
  // accept() picks them up.
  if (::listen(listening, 64) != 0) {
    error = "cannot listen on " + bind_address + ":" + port_text + ": " + last_error();
    close_socket(listening);
    return kInvalidSocket;
  }

  return listening;
}

socket_t accept_client(socket_t listen_socket, std::string& peer, std::string& error) {
  sockaddr_in address{};
#ifdef _WIN32
  int address_length = sizeof(address);
#else
  socklen_t address_length = sizeof(address);
#endif

  const socket_t client = ::accept(listen_socket, reinterpret_cast<sockaddr*>(&address), &address_length);
  if (client == kInvalidSocket) {
    error = last_error();
    return kInvalidSocket;
  }

  char host[INET_ADDRSTRLEN] = {0};
  if (inet_ntop(AF_INET, &address.sin_addr, host, sizeof(host)) != nullptr) {
    peer = std::string(host) + ":" + std::to_string(ntohs(address.sin_port));
  } else {
    peer = "unknown";
  }
  return client;
}

bool wait_readable(socket_t socket, int timeout_ms) {
#ifdef _WIN32
  fd_set readable;
  FD_ZERO(&readable);
  FD_SET(socket, &readable);
  timeval timeout{};
  timeout.tv_sec = timeout_ms / 1000;
  timeout.tv_usec = (timeout_ms % 1000) * 1000;
  const int ready = ::select(0, &readable, nullptr, nullptr, &timeout);
  return ready > 0;
#else
  pollfd entry{};
  entry.fd = socket;
  entry.events = POLLIN;
  const int ready = ::poll(&entry, 1, timeout_ms);
  return ready > 0;
#endif
}

bool send_all(socket_t socket, const std::string& data) {
  std::size_t sent = 0;
  while (sent < data.size()) {
    const int chunk = static_cast<int>(data.size() - sent);
#ifdef MSG_NOSIGNAL
    const int written = static_cast<int>(::send(socket, data.data() + sent, chunk, MSG_NOSIGNAL));
#else
    const int written = ::send(socket, data.data() + sent, chunk, 0);
#endif
    if (written < 0) {
      const int code = last_error_code();
      if (was_interrupted(code)) {
        continue;
      }
      return false;
    }
    if (written == 0) {
      return false;
    }
    sent += static_cast<std::size_t>(written);
  }
  return true;
}

int recv_some(socket_t socket, char* buffer, int length) {
  for (;;) {
    const int read = static_cast<int>(::recv(socket, buffer, length, 0));
    if (read < 0) {
      const int code = last_error_code();
      if (was_interrupted(code)) {
        continue;
      }
    }
    return read;
  }
}

std::uint16_t local_port(socket_t socket) {
  sockaddr_in address{};
#ifdef _WIN32
  int length = sizeof(address);
#else
  socklen_t length = sizeof(address);
#endif
  if (getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
    return 0;
  }
  return ntohs(address.sin_port);
}

void shutdown_socket(socket_t socket) {
  if (socket == kInvalidSocket) {
    return;
  }
#ifdef _WIN32
  ::shutdown(socket, SD_BOTH);
#else
  ::shutdown(socket, SHUT_RDWR);
#endif
}

void close_socket(socket_t socket) {
  if (socket == kInvalidSocket) {
    return;
  }
#ifdef _WIN32
  ::closesocket(socket);
#else
  ::close(socket);
#endif
}

}  // namespace net
