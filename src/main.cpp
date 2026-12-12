// Remote PC Control Server
//
// A small TCP server that lets an authenticated client trigger a fixed set of
// actions on the host machine (open a site, launch an app, shut the PC down).
// See README.md for the protocol and docs/ARCHITECTURE.md for the design.

#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <thread>

#include "auth.hpp"
#include "command.hpp"
#include "logger.hpp"
#include "net.hpp"
#include "server.hpp"
#include "stats.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

// Set from a signal handler, read by the main loop. sig_atomic_t is the only
// type the C++ standard allows to be touched from a handler.
volatile std::sig_atomic_t g_stop_requested = 0;

#ifdef _WIN32
BOOL WINAPI console_handler(DWORD event) {
  if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT) {
    g_stop_requested = 1;
    return TRUE;
  }
  return FALSE;
}
#endif

void print_usage(const char* program) {
  std::cout << "Remote PC Control Server\n\n"
            << "Usage: " << program << " [options]\n\n"
            << "  --port <n>            TCP port to listen on (default 8000, 0 = pick a free port)\n"
            << "  --bind <address>      IPv4 address to bind (default 0.0.0.0)\n"
            << "  --max-clients <n>     maximum simultaneous clients (default 16)\n"
            << "  --token <secret>      shared secret (visible in the process list; prefer --token-file)\n"
            << "  --token-file <path>   file holding the shared secret (default token.txt)\n"
            << "  --dry-run             log what each command would do instead of doing it\n"
            << "  --help                show this help\n";
}

bool parse_number(const std::string& text, long& value) {
  try {
    std::size_t consumed = 0;
    value = std::stol(text, &consumed);
    return consumed == text.size();
  } catch (const std::exception&) {
    return false;
  }
}

bool read_option_value(int argc, char** argv, int& index, std::string& value) {
  if (index + 1 >= argc) {
    return false;
  }
  value = argv[++index];
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  ServerConfig config;
  std::string token;
  std::string token_file = "token.txt";
  bool token_from_file = true;

  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    std::string value;

    if (argument == "--help" || argument == "-h") {
      print_usage(argv[0]);
      return 0;
    } else if (argument == "--dry-run") {
      config.dry_run = true;
    } else if (argument == "--port") {
      if (!read_option_value(argc, argv, i, value)) {
        std::cerr << "error: --port needs a value\n";
        return 2;
      }
      long number = 0;
      if (!parse_number(value, number) || number < 0 || number > 65535) {
        std::cerr << "error: --port needs a number between 0 and 65535\n";
        return 2;
      }
      config.port = static_cast<std::uint16_t>(number);
    } else if (argument == "--bind") {
      if (!read_option_value(argc, argv, i, value)) {
        std::cerr << "error: --bind needs a value\n";
        return 2;
      }
      config.bind_address = value;
    } else if (argument == "--max-clients") {
      if (!read_option_value(argc, argv, i, value)) {
        std::cerr << "error: --max-clients needs a value\n";
        return 2;
      }
      long number = 0;
      if (!parse_number(value, number) || number < 1 || number > 1000) {
        std::cerr << "error: --max-clients needs a number between 1 and 1000\n";
        return 2;
      }
      config.max_clients = static_cast<std::size_t>(number);
    } else if (argument == "--token") {
      if (!read_option_value(argc, argv, i, token)) {
        std::cerr << "error: --token needs a value\n";
        return 2;
      }
      token_from_file = false;
    } else if (argument == "--token-file") {
      if (!read_option_value(argc, argv, i, token_file)) {
        std::cerr << "error: --token-file needs a value\n";
        return 2;
      }
      token_from_file = true;
    } else {
      std::cerr << "error: unknown option '" << argument << "'\n";
      print_usage(argv[0]);
      return 2;
    }
  }

  if (token_from_file) {
    std::string error;
    if (!Auth::load_file(token_file, token, error)) {
      std::cerr << "error: " << error << "\n\n"
                << "Create the file with a long random secret, for example:\n"
                << "  PowerShell:  -join ((48..57)+(65..90)+(97..122) | Get-Random -Count 40 | % {[char]$_}) | Set-Content token.txt\n"
                << "  Linux/macOS: head -c 32 /dev/urandom | base64 > token.txt\n\n"
                << "Or pass the secret directly with --token <secret>.\n";
      return 2;
    }
  }

  if (token.size() < 16) {
    std::cerr << "warning: the token is shorter than 16 characters and easy to guess\n";
  }

  if (!net::startup()) {
    std::cerr << "error: socket library initialisation failed\n";
    return 1;
  }

  Logger::instance().info("Remote PC Control Server 1.0 starting");

  Auth auth(token);
  Stats stats;
  const CommandRegistry registry = build_default_registry(config.dry_run);
  Server server(config, auth, registry, stats);

  std::string error;
  if (!server.start(error)) {
    std::cerr << "error: " << error << "\n";
    net::cleanup();
    return 1;
  }

  std::cout << "listening on " << config.bind_address << ":" << server.port()
            << (config.dry_run ? " (dry-run)" : "") << "\n"
            << "press Ctrl+C to stop\n"
            << std::flush;

#ifdef _WIN32
  SetConsoleCtrlHandler(console_handler, TRUE);
#else
  std::signal(SIGINT, [](int) { g_stop_requested = 1; });
  std::signal(SIGTERM, [](int) { g_stop_requested = 1; });
  std::signal(SIGPIPE, SIG_IGN);
#endif

  std::thread accept_thread([&server]() { server.run(); });

  while (g_stop_requested == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  server.stop();
  if (accept_thread.joinable()) {
    accept_thread.join();
  }

  net::cleanup();
  return 0;
}
