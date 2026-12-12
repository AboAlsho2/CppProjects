#include "server.hpp"

#include <utility>

#include "logger.hpp"

Server::Server(ServerConfig config, const Auth& auth, const CommandRegistry& registry,
               Stats& stats)
    : config_(std::move(config)), auth_(auth), registry_(registry), stats_(stats) {}

Server::~Server() { stop(); }

bool Server::start(std::string& error) {
  const socket_t listening = net::listen_on(config_.bind_address, config_.port, error);
  if (listening == kInvalidSocket) {
    return false;
  }
  listen_socket_.store(listening);
  bound_port_ = net::local_port(listening);
  running_ = true;
  Logger::instance().info("listening on " + config_.bind_address + ":" +
                          std::to_string(bound_port_) + " (max " +
                          std::to_string(config_.max_clients) + " clients, " +
                          std::to_string(registry_.size()) + " whitelisted commands" +
                          (config_.dry_run ? ", dry-run" : "") + ")");
  return true;
}

std::uint16_t Server::port() const { return bound_port_; }

void Server::run() {
  if (!running_) {
    return;
  }
  accept_loop();
}

void Server::accept_loop() {
  // The accept loop owns the listening socket: it reads the handle once and
  // closes it itself on the way out, so no other thread touches it while the
  // loop is polling it.
  const socket_t listening = listen_socket_.load();

  while (running_) {
    // The timeout lets the loop notice stop() without depending on a signal
    // interrupting a blocking accept().
    if (!net::wait_readable(listening, 200)) {
      reap_finished();
      continue;
    }

    std::string peer;
    std::string error;
    const socket_t client = net::accept_client(listening, peer, error);
    if (client == kInvalidSocket) {
      if (running_) {
        Logger::instance().error("accept failed: " + error);
      }
      continue;
    }

    reap_finished();

    std::size_t live = 0;
    {
      std::lock_guard<std::mutex> guard(threads_mutex_);
      live = workers_.size();
    }
    if (live >= config_.max_clients) {
      Logger::instance().warn("rejecting " + peer + ": connection limit reached");
      const std::string busy = "-ERR server busy, try again later\r\n";
      net::send_all(client, busy);
      net::close_socket(client);
      continue;
    }

    start_worker(client, peer);
  }

  net::close_socket(listening);
  listen_socket_.store(kInvalidSocket);
  stop();
}

void Server::start_worker(socket_t client, const std::string& peer) {
  auto worker = std::make_unique<Worker>();
  worker->session = std::make_shared<Session>(client, peer, auth_, registry_, stats_);

  Worker* raw = worker.get();
  worker->thread = std::thread([raw]() {
    raw->session->run();
    raw->done = true;
  });

  std::lock_guard<std::mutex> guard(threads_mutex_);
  workers_.push_back(std::move(worker));
}

void Server::reap_finished() {
  std::vector<std::unique_ptr<Worker>> finished;
  {
    std::lock_guard<std::mutex> guard(threads_mutex_);
    auto it = workers_.begin();
    while (it != workers_.end()) {
      if ((*it)->done) {
        finished.push_back(std::move(*it));
        it = workers_.erase(it);
      } else {
        ++it;
      }
    }
  }
  for (auto& worker : finished) {
    if (worker->thread.joinable()) {
      worker->thread.join();
    }
  }
}

void Server::stop() {
  if (!running_.exchange(false)) {
    return;
  }

  Logger::instance().info("shutting down");

  std::vector<std::unique_ptr<Worker>> workers;
  {
    std::lock_guard<std::mutex> guard(threads_mutex_);
    workers.swap(workers_);
  }

  for (auto& worker : workers) {
    worker->session->stop();
  }
  for (auto& worker : workers) {
    if (worker->thread.joinable()) {
      worker->thread.join();
    }
  }

  const Stats::Snapshot snapshot = stats_.snapshot();
  Logger::instance().info("stopped after " + std::to_string(snapshot.total_connections) +
                          " connection(s) and " + std::to_string(snapshot.commands_executed) +
                          " command(s)");
}
