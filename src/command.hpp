#ifndef RPC_COMMAND_HPP
#define RPC_COMMAND_HPP

#include <functional>
#include <map>
#include <string>
#include <vector>

struct CommandResult {
  bool ok = true;
  std::string message;
};

using CommandHandler = std::function<CommandResult(const std::vector<std::string>& args)>;

// The command whitelist.
//
// A command is executable only if it was registered here at startup with a
// handler written by the developer. The client's text is used as a map key and
// nothing else: it is never concatenated into a shell string, so an unknown or
// malformed command can only ever be rejected.
class CommandRegistry {
 public:
  void add(std::string name, std::string usage, std::string description, CommandHandler handler);

  bool contains(const std::string& name) const;
  CommandResult run(const std::string& name, const std::vector<std::string>& args) const;

  // Multi-line help text listing every allowed command, one per line.
  std::string help_text() const;

  std::size_t size() const;

 private:
  struct Entry {
    std::string usage;
    std::string description;
    CommandHandler handler;
  };

  std::map<std::string, Entry> commands_;
};

// Builds the whitelist used by the server. When dry_run is true the handlers
// report what they would do instead of touching the machine, which is how the
// integration test runs the server without opening windows on the host.
CommandRegistry build_default_registry(bool dry_run);

#endif  // RPC_COMMAND_HPP
