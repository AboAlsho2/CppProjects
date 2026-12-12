#include "auth.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace {

std::string trim(const std::string& text) {
  const auto begin = std::find_if_not(text.begin(), text.end(),
                                      [](unsigned char c) { return std::isspace(c) != 0; });
  const auto end = std::find_if_not(text.rbegin(), text.rend(),
                                    [](unsigned char c) { return std::isspace(c) != 0; })
                       .base();
  if (begin >= end) {
    return std::string();
  }
  return std::string(begin, end);
}

}  // namespace

bool constant_time_equal(const std::string& left, const std::string& right) {
  const std::size_t max_length = std::max(left.size(), right.size());
  std::size_t difference = left.size() ^ right.size();
  for (std::size_t i = 0; i < max_length; ++i) {
    const unsigned char a = i < left.size() ? static_cast<unsigned char>(left[i]) : 0;
    const unsigned char b = i < right.size() ? static_cast<unsigned char>(right[i]) : 0;
    difference |= static_cast<std::size_t>(a ^ b);
  }
  return difference == 0;
}

Auth::Auth(std::string token) : token_(std::move(token)) {}

bool Auth::configured() const { return !token_.empty(); }

bool Auth::verify(const std::string& candidate) const {
  if (token_.empty()) {
    return false;
  }
  return constant_time_equal(candidate, token_);
}

bool Auth::load_file(const std::string& path, std::string& token, std::string& error) {
  std::ifstream input(path);
  if (!input) {
    error = "cannot open token file '" + path + "'";
    return false;
  }
  std::ostringstream buffer;
  buffer << input.rdbuf();
  token = trim(buffer.str());
  if (token.empty()) {
    error = "token file '" + path + "' is empty";
    return false;
  }
  return true;
}
