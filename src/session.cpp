#include "session.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>
#include <vector>

#include "logger.hpp"

namespace {

// Keeps echoed text printable so a client cannot inject terminal control codes
// into the server log or another line of the protocol.
std::string printable(const std::string& text, std::size_t limit) {
  std::string cleaned;
  for (char character : text) {
    if (cleaned.size() >= limit) {
      break;
    }
    const unsigned char value = static_cast<unsigned char>(character);
    cleaned.push_back(std::isprint(value) != 0 ? character : '?');
  }
  return cleaned;
}

std::vector<std::string> split_words(const std::string& line) {
  std::vector<std::string> words;
  std::istringstream stream(line);
  std::string word;
  while (stream >> word) {
    words.push_back(word);
  }
  return words;
}

std::string lowercase(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

std::string trim_end(std::string text) {
  const auto end = std::find_if_not(text.rbegin(), text.rend(),
                                    [](unsigned char c) { return std::isspace(c) != 0; })
                       .base();
  text.erase(end, text.end());
  return text;
}

}  // namespace

Session::Session(socket_t client, std::string peer, const Auth& auth,
                 const CommandRegistry& registry, Stats& stats)
    : client_(client), peer_(std::move(peer)), auth_(auth), registry_(registry), stats_(stats) {}

void Session::stop() {
  stopped_ = true;
  net::shutdown_socket(client_);
}

bool Session::send_line(const std::string& line) {
  const std::string payload = line + "\r\n";
  if (!net::send_all(client_, payload)) {
    return false;
  }
  stats_.add_bytes_sent(payload.size());
  return true;
}

void Session::send_help() {
  send_line("+OK commands:");
  std::istringstream lines(registry_.help_text());
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty()) {
      send_line(line);
    }
  }
  send_line("  stats                    server counters");
  send_line("  help                     this list");
  send_line("  quit                     close the connection");
  send_line("+OK end");
}

void Session::send_stats() {
  const Stats::Snapshot snapshot = stats_.snapshot();
  const long long uptime = static_cast<long long>(std::time(nullptr) - snapshot.started_at);

  send_line("+OK stats:");
  send_line("  uptime_seconds=" + std::to_string(uptime));
  send_line("  total_connections=" + std::to_string(snapshot.total_connections));
  send_line("  active_connections=" + std::to_string(snapshot.active_connections));
  send_line("  authenticated_sessions=" + std::to_string(snapshot.authenticated_sessions));
  send_line("  auth_failures=" + std::to_string(snapshot.auth_failures));
  send_line("  commands_executed=" + std::to_string(snapshot.commands_executed));
  send_line("  commands_rejected=" + std::to_string(snapshot.commands_rejected));
  send_line("  bytes_received=" + std::to_string(snapshot.bytes_received));
  send_line("  bytes_sent=" + std::to_string(snapshot.bytes_sent));
  for (const auto& entry : snapshot.per_command) {
    send_line("  command." + entry.first + "=" + std::to_string(entry.second));
  }
  send_line("+OK end");
}

bool Session::handle_auth(const std::vector<std::string>& args) {
  if (args.size() != 2) {
    send_line("-ERR usage: AUTH <token>");
    return true;
  }

  if (auth_.verify(args[1])) {
    authenticated_ = true;
    stats_.authentication_succeeded();
    Logger::instance().info("client " + peer_ + " authenticated");
    send_line("+OK authenticated");
    return true;
  }

  ++failed_attempts_;
  stats_.authentication_failed();
  Logger::instance().warn("client " + peer_ + " failed authentication (attempt " +
                          std::to_string(failed_attempts_) + "/" +
                          std::to_string(kMaxAuthAttempts) + ")");
  const int remaining = kMaxAuthAttempts - failed_attempts_;
  if (remaining <= 0) {
    send_line("-ERR too many failed authentication attempts");
    return false;
  }
  send_line("-ERR invalid token (" + std::to_string(remaining) + " attempts left)");
  return true;
}

bool Session::handle_line(const std::string& raw_line, bool& close_after) {
  const std::string line = trim_end(raw_line);
  const std::vector<std::string> words = split_words(line);
  if (words.empty()) {
    send_line("-ERR empty command");
    return true;
  }

  const std::string verb = lowercase(words[0]);
  std::vector<std::string> args;
  for (std::size_t i = 1; i < words.size(); ++i) {
    args.push_back(words[i]);
  }

  // Some whitelisted names contain a space ("power off", "visual studio"), so
  // the whole line is tried as a command name before falling back to
  // "<verb> <arguments>".
  const std::string whole_line = lowercase(line);

  if (verb == "quit" || verb == "exit") {
    send_line("+OK bye");
    close_after = true;
    return true;
  }

  if (verb == "auth") {
    // The full argument list is needed: AUTH takes the token as its second word.
    std::vector<std::string> with_verb;
    with_verb.push_back(words[0]);
    with_verb.insert(with_verb.end(), args.begin(), args.end());
    if (!handle_auth(with_verb)) {
      close_after = true;
      return true;
    }
    return true;
  }

  if (!authenticated_) {
    stats_.command_rejected();
    send_line("-ERR authentication required");
    return true;
  }

  if (verb == "help") {
    send_help();
    return true;
  }
  if (verb == "stats") {
    send_stats();
    return true;
  }

  if (registry_.contains(whole_line)) {
    const CommandResult result = registry_.run(whole_line, {});
    stats_.command_executed(whole_line);
    if (result.ok) {
      Logger::instance().info("client " + peer_ + " ran '" + printable(whole_line, 64) + "': " +
                              printable(result.message, 200));
      send_line("+OK " + result.message);
    } else {
      Logger::instance().warn("client " + peer_ + " command '" + printable(whole_line, 64) +
                              "' failed: " + printable(result.message, 200));
      send_line("-ERR " + result.message);
    }
    return true;
  }

  if (!registry_.contains(verb)) {
    stats_.command_rejected();
    send_line("-ERR unknown command '" + printable(words[0], 64) + "'");
    return true;
  }

  const CommandResult result = registry_.run(verb, args);
  stats_.command_executed(verb);
  if (result.ok) {
    Logger::instance().info("client " + peer_ + " ran '" + printable(verb, 64) + "': " +
                            printable(result.message, 200));
    send_line("+OK " + result.message);
  } else {
    Logger::instance().warn("client " + peer_ + " command '" + printable(verb, 64) +
                            "' failed: " + printable(result.message, 200));
    send_line("-ERR " + result.message);
  }
  return true;
}

void Session::run() {
  Logger::instance().info("session started for " + peer_);
  stats_.connection_opened();

  bool close_after = false;
  send_line("+OK Remote PC Control Server 1.0 - AUTH <token> required, then HELP");

  char chunk[1024];
  while (!stopped_ && !close_after) {
    const int received = net::recv_some(client_, chunk, static_cast<int>(sizeof(chunk)));
    if (received <= 0) {
      break;
    }
    stats_.add_bytes_received(static_cast<std::size_t>(received));
    buffer_.append(chunk, static_cast<std::size_t>(received));

    std::size_t newline = buffer_.find('\n');
    while (newline != std::string::npos) {
      std::string line = buffer_.substr(0, newline);
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      buffer_.erase(0, newline + 1);

      if (line.size() > kMaxLineLength) {
        send_line("-ERR line too long (max " + std::to_string(kMaxLineLength) + " bytes)");
        close_after = true;
        break;
      }
      if (!handle_line(line, close_after)) {
        close_after = true;
        break;
      }
      if (close_after) {
        break;
      }
      newline = buffer_.find('\n');
    }

    if (buffer_.size() > kMaxLineLength * 4) {
      send_line("-ERR line too long");
      close_after = true;
    }
  }

  stats_.connection_closed();
  net::shutdown_socket(client_);
  net::close_socket(client_);
  Logger::instance().info("session ended for " + peer_);
}
