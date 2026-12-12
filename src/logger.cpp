#include "logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace {

const char* level_tag(LogLevel level) {
  switch (level) {
    case LogLevel::Info:
      return "INFO";
    case LogLevel::Warn:
      return "WARN";
    case LogLevel::Error:
      return "ERROR";
  }
  return "INFO";
}

std::string timestamp() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
  const auto millis =
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;

  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &seconds);
#else
  localtime_r(&seconds, &local);
#endif

  std::ostringstream out;
  out << std::put_time(&local, "%Y-%m-%d %H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
      << millis;
  return out.str();
}

}  // namespace

Logger& Logger::instance() {
  static Logger logger;
  return logger;
}

void Logger::info(const std::string& message) { write(LogLevel::Info, message); }
void Logger::warn(const std::string& message) { write(LogLevel::Warn, message); }
void Logger::error(const std::string& message) { write(LogLevel::Error, message); }

void Logger::write(LogLevel level, const std::string& message) {
  std::lock_guard<std::mutex> guard(mutex_);
  std::cout << timestamp() << " [" << level_tag(level) << "] " << message << std::endl;
}
