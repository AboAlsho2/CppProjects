#ifndef RPC_AUTH_HPP
#define RPC_AUTH_HPP

#include <string>

// Compares two strings without short-circuiting on the first differing byte, so
// the comparison time does not leak how much of a guessed token was correct.
bool constant_time_equal(const std::string& left, const std::string& right);

// Holds the shared secret a client must present before it can run commands.
class Auth {
 public:
  explicit Auth(std::string token);

  bool configured() const;
  bool verify(const std::string& candidate) const;

  // Reads the token from a file and trims trailing whitespace/newlines.
  static bool load_file(const std::string& path, std::string& token, std::string& error);

 private:
  std::string token_;
};

#endif  // RPC_AUTH_HPP
