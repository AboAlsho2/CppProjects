#include "command.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "platform.hpp"

namespace {

struct AppSpec {
  std::string label;
  std::string protocol;                 // registered URL scheme, tried first
  std::vector<std::string> candidates;  // absolute paths or names on PATH
};

CommandResult open_site(const std::string& url, bool dry_run) {
  if (dry_run) {
    return CommandResult{true, "dry-run: would open " + url};
  }
  std::string error;
  if (!platform::open_url(url, error)) {
    return CommandResult{false, "could not open " + url + ": " + error};
  }
  return CommandResult{true, "opened " + url};
}

CommandResult launch_app(const AppSpec& spec, bool dry_run) {
  if (dry_run) {
    return CommandResult{true, "dry-run: would launch " + spec.label};
  }

  std::string error;
  if (!spec.protocol.empty() && platform::open_url(spec.protocol, error)) {
    return CommandResult{true, "launched " + spec.label};
  }

  for (const std::string& candidate : spec.candidates) {
    std::string candidate_error;
    if (platform::launch(candidate, candidate_error)) {
      return CommandResult{true, "launched " + spec.label};
    }
    error = candidate_error;
  }

  return CommandResult{false, "could not launch " + spec.label + ": " + error +
                                  " (edit the candidate paths in src/command.cpp)"};
}

std::vector<std::string> with_home(const std::vector<std::string>& paths) {
  std::vector<std::string> resolved;
  const std::string home = platform::home_directory();
  for (const std::string& path : paths) {
    if (path.rfind("%HOME%", 0) == 0) {
      if (!home.empty()) {
        resolved.push_back(home + path.substr(6));
      }
    } else {
      resolved.push_back(path);
    }
  }
  return resolved;
}

// Guards handlers that must take no arguments: "google extra" is rejected
// instead of silently ignoring the extra word.
bool wants_no_arguments(const std::vector<std::string>& args, const std::string& name,
                        CommandResult& result) {
  if (args.empty()) {
    return true;
  }
  result = CommandResult{false, "'" + name + "' takes no arguments"};
  return false;
}

}  // namespace

void CommandRegistry::add(std::string name, std::string usage, std::string description,
                          CommandHandler handler) {
  commands_[std::move(name)] = Entry{std::move(usage), std::move(description), std::move(handler)};
}

bool CommandRegistry::contains(const std::string& name) const {
  return commands_.find(name) != commands_.end();
}

CommandResult CommandRegistry::run(const std::string& name,
                                   const std::vector<std::string>& args) const {
  const auto entry = commands_.find(name);
  if (entry == commands_.end()) {
    return CommandResult{false, "unknown command '" + name + "'"};
  }
  return entry->second.handler(args);
}

std::string CommandRegistry::help_text() const {
  std::size_t width = 0;
  for (const auto& item : commands_) {
    width = std::max(width, item.second.usage.size());
  }

  std::string text;
  for (const auto& item : commands_) {
    std::string line = "  " + item.second.usage;
    line.append(width - item.second.usage.size() + 2, ' ');
    line += item.second.description;
    line += "\n";
    text += line;
  }
  return text;
}

std::size_t CommandRegistry::size() const { return commands_.size(); }

CommandRegistry build_default_registry(bool dry_run) {
  CommandRegistry registry;

  const auto site = [dry_run, &registry](const std::string& name, const std::string& url,
                                         const std::string& description) {
    registry.add(
        name, name, description,
        [url, dry_run, name](const std::vector<std::string>& args) {
          CommandResult rejected;
          if (!wants_no_arguments(args, name, rejected)) {
            return rejected;
          }
          return open_site(url, dry_run);
        });
  };

  const auto app = [dry_run, &registry](const std::string& name, AppSpec spec,
                                        const std::string& description) {
    registry.add(
        name, name, description,
        [spec, dry_run, name](const std::vector<std::string>& args) {
          CommandResult rejected;
          if (!wants_no_arguments(args, name, rejected)) {
            return rejected;
          }
          return launch_app(spec, dry_run);
        });
  };

  site("google", "https://www.google.com", "open Google in the default browser");
  site("youtube", "https://www.youtube.com", "open YouTube");
  site("github", "https://www.github.com", "open GitHub");
  site("linkedin", "https://www.linkedin.com", "open LinkedIn");
  site("facebook", "https://www.facebook.com", "open Facebook");
  site("amazon", "https://www.amazon.com", "open Amazon");
  site("chatgpt", "https://chatgpt.com", "open ChatGPT");

  app("vscode", AppSpec{"Visual Studio Code", "vscode://",
                        with_home({"%HOME%/AppData/Local/Programs/Microsoft VS Code/Code.exe",
                                   "C:/Program Files/Microsoft VS Code/Code.exe", "code"})},
      "launch Visual Studio Code");
  app("visual studio",
      AppSpec{"Visual Studio 2022", "",
              {"C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/devenv.exe",
               "C:/Program Files/Microsoft Visual Studio/2022/Professional/Common7/IDE/devenv.exe"}},
      "launch Visual Studio 2022");
  app("chrome", AppSpec{"Google Chrome", "",
                        {"C:/Program Files/Google/Chrome/Application/chrome.exe",
                         "C:/Program Files (x86)/Google/Chrome/Application/chrome.exe", "chrome",
                         "google-chrome"}},
      "launch Google Chrome");
  app("edge", AppSpec{"Microsoft Edge", "",
                      {"C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
                       "C:/Program Files/Microsoft/Edge/Application/msedge.exe", "msedge"}},
      "launch Microsoft Edge");
  app("whatsapp", AppSpec{"WhatsApp", "whatsapp://", {}}, "launch WhatsApp");
  app("telegram", AppSpec{"Telegram", "tg://",
                          with_home({"%HOME%/AppData/Roaming/Telegram Desktop/Telegram.exe",
                                     "telegram-desktop"})},
      "launch Telegram");
  app("discord", AppSpec{"Discord", "discord://",
                         with_home({"%HOME%/AppData/Local/Discord/Update.exe", "discord"})},
      "launch Discord");
  app("alarm", AppSpec{"Windows Clock", "ms-clock://", {}}, "open the Windows Clock app");
  app("obs", AppSpec{"OBS Studio", "",
                     {"C:/Program Files/obs-studio/bin/64bit/obs64.exe", "obs"}},
      "launch OBS Studio");
  app("pes19", AppSpec{"PES 2019", "", {"D:/Games/pes19/pes2019.exe"}}, "launch PES 2019");

  registry.add(
      "power off", "power off", "shut the computer down",
      [dry_run](const std::vector<std::string>& args) {
        CommandResult rejected;
        if (!wants_no_arguments(args, "power off", rejected)) {
          return rejected;
        }
        if (dry_run) {
          return CommandResult{true, "dry-run: would shut the computer down"};
        }
        std::string error;
        if (!platform::shutdown_host(error)) {
          return CommandResult{false, "could not shut down: " + error};
        }
        return CommandResult{true, "shutting down"};
      });

  return registry;
}
