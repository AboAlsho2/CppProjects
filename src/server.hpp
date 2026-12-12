#ifndef RPC_SERVER_HPP
#define RPC_SERVER_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "auth.hpp"
#include "command.hpp"
#include "net.hpp"
#include "session.hpp"
#include "stats.hpp"

struct ServerConfig {
  std::string bind_address = "0.0.0.0";
  std::uint16_t port = 8000;
  std::size_t max_clients = 16;
  bool dry_run = false;
};

// The listening server.
//
// The main thread runs accept_loop(); every accepted connection becomes a
// Session handled by its own std::thread. The thread table and the running
// flag are the only mutable state the main thread shares with the workers, and
// both are guarded by threads_mutex_ / std::atomic.
class Server {
 public:
  Server(ServerConfig config, const Auth& auth, const CommandRegistry& registry, Stats& stats);
  ~Server();

  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  bool start(std::string& error);

  // Blocks until stop() is called from another thread or a signal is raised.
  void run();

  // Stops accepting, disconnects every client and joins every worker thread.
  void stop();

  std::uint16_t port() const;

 private:
  struct Worker {
    std::shared_ptr<Session> session;
    std::thread thread;
    std::atomic<bool> done{false};
  };

  void accept_loop();
  void start_worker(socket_t client, const std::string& peer);
  void reap_finished();  // joins and removes workers that already returned

  ServerConfig config_;
  const Auth& auth_;
  const CommandRegistry& registry_;
  Stats& stats_;

  std::atomic<socket_t> listen_socket_{kInvalidSocket};
  std::uint16_t bound_port_ = 0;
  std::atomic<bool> running_{false};

  std::mutex threads_mutex_;
  std::vector<std::unique_ptr<Worker>> workers_;
};

#endif  // RPC_SERVER_HPP
