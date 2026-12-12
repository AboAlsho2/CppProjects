#ifndef RPC_PLATFORM_HPP
#define RPC_PLATFORM_HPP

#include <string>
#include <vector>

// OS-level actions the whitelist is allowed to trigger.
// Every call takes a fixed, developer-written argument: no client input ever
// reaches a shell or a command line here.
namespace platform {

// Opens a URL with the default browser / registered handler.
bool open_url(const std::string& url, std::string& error);

// Launches an application by absolute path or by name found on PATH.
bool launch(const std::string& program, std::string& error);

// Runs a fixed program with fixed arguments and does not wait for it.
bool spawn_detached(const std::vector<std::string>& argv, std::string& error);

bool file_exists(const std::string& path);

// Per-user profile directory (USERPROFILE on Windows, HOME elsewhere).
std::string home_directory();

// Powers the machine off. Only reachable through the whitelisted "power off"
// command.
bool shutdown_host(std::string& error);

}  // namespace platform

#endif  // RPC_PLATFORM_HPP
