#ifndef RPC_SESSION_HPP
#define RPC_SESSION_HPP

#include <atomic>
#include <cstddef>
#include <string>

#include "auth.hpp"
#include "command.hpp"
#include "net.hpp"
#include "stats.hpp"

// One connected client. Each session runs on its own thread and owns its
// socket, its read buffer and its authentication state; nothing in here is
// shared with another session except the const Auth / CommandRegistry and the
// mutex-protected Stats.
class Session {
 public:
  static constexpr std::size_t kMaxLineLength = 512;
  static constexpr int kMaxAuthAttempts = 3;

  Session(socket_t client, std::string peer, const Auth& auth, const CommandRegistry& registry,
          Stats& stats);

  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  void run();   // protocol loop; returns when the client leaves or fails
  void stop();  // thread-safe: makes a blocked run() return

 private:
  bool send_line(const std::string& line);
  bool handle_line(const std::string& line, bool& close_after);
  bool handle_auth(const std::vector<std::string>& args);
  void send_stats();
  void send_help();

  socket_t client_;
  std::string peer_;
  const Auth& auth_;
  const CommandRegistry& registry_;
  Stats& stats_;

  std::atomic<bool> stopped_{false};
  bool authenticated_ = false;
  int failed_attempts_ = 0;
  std::string buffer_;
};

#endif  // RPC_SESSION_HPP
