#ifndef RPC_LOGGER_HPP
#define RPC_LOGGER_HPP

#include <mutex>
#include <string>

enum class LogLevel { Info, Warn, Error };

// One process-wide log sink. Every thread writes through the same object, so a
// mutex keeps log lines from interleaving.
class Logger {
 public:
  static Logger& instance();

  void info(const std::string& message);
  void warn(const std::string& message);
  void error(const std::string& message);

 private:
  void write(LogLevel level, const std::string& message);

  std::mutex mutex_;
};

#endif  // RPC_LOGGER_HPP
