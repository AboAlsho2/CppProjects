#include "platform.hpp"

#include <cstdlib>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace platform {
namespace {

#ifdef _WIN32
bool shell_open(const std::string& target, const std::string& arguments, std::string& error) {
  const HINSTANCE result = ShellExecuteA(nullptr, "open", target.c_str(),
                                         arguments.empty() ? nullptr : arguments.c_str(), nullptr,
                                         SW_SHOWNORMAL);
  const INT_PTR code = reinterpret_cast<INT_PTR>(result);
  if (code <= 32) {
    error = "ShellExecute failed for '" + target + "' (code " + std::to_string(code) + ")";
    return false;
  }
  return true;
}
#endif

#ifndef _WIN32
bool spawn_posix(const std::vector<std::string>& argv, std::string& error) {
  if (argv.empty()) {
    error = "empty command";
    return false;
  }

  const pid_t pid = ::fork();
  if (pid < 0) {
    error = std::string("fork failed: ") + std::strerror(errno);
    return false;
  }
  if (pid == 0) {
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, STDIN_FILENO);
      ::dup2(devnull, STDOUT_FILENO);
      ::dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO) {
        ::close(devnull);
      }
    }
    std::vector<char*> raw;
    raw.reserve(argv.size() + 1);
    for (const std::string& argument : argv) {
      raw.push_back(const_cast<char*>(argument.c_str()));
    }
    raw.push_back(nullptr);
    ::execvp(raw[0], raw.data());
    ::_exit(127);  // exec failed: tell the parent "not found"
  }

  // Give the child a moment to fail on exec, then stop waiting: GUI programs
  // keep running and must not block the server thread.
  int status = 0;
  for (int attempt = 0; attempt < 20; ++attempt) {
    const pid_t result = ::waitpid(pid, &status, WNOHANG);
    if (result == pid) {
      if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        error = "program not found: " + argv[0];
        return false;
      }
      return true;
    }
    if (result < 0) {
      return true;
    }
    ::usleep(5000);
  }
  return true;
}
#endif

}  // namespace

bool open_url(const std::string& url, std::string& error) {
#ifdef _WIN32
  return shell_open(url, "", error);
#else
  return spawn_posix({"xdg-open", url}, error);
#endif
}

bool launch(const std::string& program, std::string& error) {
#ifdef _WIN32
  return shell_open(program, "", error);
#else
  return spawn_posix({program}, error);
#endif
}

bool spawn_detached(const std::vector<std::string>& argv, std::string& error) {
#ifdef _WIN32
  if (argv.empty()) {
    error = "empty command";
    return false;
  }
  std::string arguments;
  for (std::size_t i = 1; i < argv.size(); ++i) {
    if (!arguments.empty()) {
      arguments += ' ';
    }
    arguments += argv[i];
  }
  return shell_open(argv[0], arguments, error);
#else
  return spawn_posix(argv, error);
#endif
}

bool file_exists(const std::string& path) {
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesA(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
  return ::access(path.c_str(), F_OK) == 0;
#endif
}

std::string home_directory() {
#ifdef _WIN32
  const char* home = std::getenv("USERPROFILE");
  return home != nullptr ? home : std::string();
#else
  const char* home = std::getenv("HOME");
  return home != nullptr ? home : std::string();
#endif
}

bool shutdown_host(std::string& error) {
#ifdef _WIN32
  return shell_open("shutdown.exe", "/s /f /t 0", error);
#else
  return spawn_posix({"shutdown", "-h", "now"}, error);
#endif
}

}  // namespace platform
