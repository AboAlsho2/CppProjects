#ifndef RPC_STATS_HPP
#define RPC_STATS_HPP

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <map>
#include <mutex>
#include <string>

// Server-wide counters shared by every client thread.
//
// This is the mutex-protected shared state the server is built around: each
// worker thread updates it, the "stats" command reads a consistent snapshot,
// and one std::mutex serialises every access so no update can be lost or seen
// half-applied.
class Stats {
 public:
  struct Snapshot {
    std::uint64_t total_connections = 0;
    std::uint64_t active_connections = 0;
    std::uint64_t authenticated_sessions = 0;
    std::uint64_t auth_failures = 0;
    std::uint64_t commands_executed = 0;
    std::uint64_t commands_rejected = 0;
    std::uint64_t bytes_received = 0;
    std::uint64_t bytes_sent = 0;
    std::time_t started_at = 0;
    std::map<std::string, std::uint64_t> per_command;
  };

  Stats();

  void connection_opened();
  void connection_closed();
  void authentication_succeeded();
  void authentication_failed();
  void command_executed(const std::string& name);
  void command_rejected();
  void add_bytes_received(std::size_t bytes);
  void add_bytes_sent(std::size_t bytes);

  Snapshot snapshot() const;

 private:
  mutable std::mutex mutex_;
  Snapshot data_;
};

#endif  // RPC_STATS_HPP
