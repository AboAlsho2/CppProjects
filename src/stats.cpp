#include "stats.hpp"

Stats::Stats() { data_.started_at = std::time(nullptr); }

void Stats::connection_opened() {
  std::lock_guard<std::mutex> guard(mutex_);
  ++data_.total_connections;
  ++data_.active_connections;
}

void Stats::connection_closed() {
  std::lock_guard<std::mutex> guard(mutex_);
  if (data_.active_connections > 0) {
    --data_.active_connections;
  }
}

void Stats::authentication_succeeded() {
  std::lock_guard<std::mutex> guard(mutex_);
  ++data_.authenticated_sessions;
}

void Stats::authentication_failed() {
  std::lock_guard<std::mutex> guard(mutex_);
  ++data_.auth_failures;
}

void Stats::command_executed(const std::string& name) {
  std::lock_guard<std::mutex> guard(mutex_);
  ++data_.commands_executed;
  ++data_.per_command[name];
}

void Stats::command_rejected() {
  std::lock_guard<std::mutex> guard(mutex_);
  ++data_.commands_rejected;
}

void Stats::add_bytes_received(std::size_t bytes) {
  std::lock_guard<std::mutex> guard(mutex_);
  data_.bytes_received += bytes;
}

void Stats::add_bytes_sent(std::size_t bytes) {
  std::lock_guard<std::mutex> guard(mutex_);
  data_.bytes_sent += bytes;
}

Stats::Snapshot Stats::snapshot() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return data_;
}
