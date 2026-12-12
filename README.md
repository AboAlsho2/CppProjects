# Remote PC Control Server

A C++17 TCP server that lets an authenticated client control a Windows PC from
another machine on the network: open a website, launch an application, or shut
the computer down.

The server is multithreaded (one thread per client), keeps its shared counters
behind a mutex, requires a token before it accepts any command, and only runs
commands that are on a fixed whitelist.

## Features

- **Multithreaded** - the main thread only accepts connections; every client is
  served by its own `std::thread`.
- **Mutex-protected shared state** - connection, authentication and per-command
  counters are updated by all worker threads through one `std::mutex`.
- **Token authentication** - a client must send `AUTH <token>` before any
  command; three wrong attempts close the connection.
- **Command whitelist** - commands are looked up in a registry of handlers
  written at startup. Client text is never passed to a shell or a command line,
  so an unknown or malformed command can only be rejected.
- **CMake build**, no third-party dependencies.
- **Graceful shutdown** - Ctrl+C stops accepting, disconnects every client and
  joins every worker thread.

## Project layout

| Path | Purpose |
| --- | --- |
| `src/main.cpp` | argument parsing, startup, Ctrl+C handling |
| `src/server.*` | listening socket, accept loop, worker thread table |
| `src/session.*` | one client: line protocol, auth state, command dispatch |
| `src/command.*` | the command whitelist and the actions it can run |
| `src/auth.*` | token storage and constant-time comparison |
| `src/stats.*` | mutex-protected server counters |
| `src/logger.*` | thread-safe log output |
| `src/net.*` | Winsock2 / POSIX socket wrapper |
| `src/platform.*` | opening URLs, launching programs, shutting down |
| `tests/smoke_test.py` | integration test (auth, whitelist, concurrency) |
| `docs/ARCHITECTURE.md` | how the pieces fit together |

## Build

Windows, Visual Studio 2022 (Developer PowerShell):

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The binary is `build\Release\rpc_server.exe`.

Windows, MinGW:

```bash
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Linux / macOS (the same code builds with POSIX sockets, which is how the test
suite runs in CI):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Run

The server refuses to start without a token, so create one first.

```powershell
# PowerShell
-join ((48..57) + (65..90) + (97..122) | Get-Random -Count 40 | % {[char]$_}) | Set-Content token.txt
```

```bash
# Linux / macOS
head -c 32 /dev/urandom | base64 > token.txt
```

```powershell
.\build\Release\rpc_server.exe --port 8000 --bind 0.0.0.0 --token-file token.txt
```

| Option | Default | Meaning |
| --- | --- | --- |
| `--port <n>` | `8000` | TCP port to listen on (`0` picks a free port) |
| `--bind <address>` | `0.0.0.0` | IPv4 address to bind; use your LAN IP to restrict access |
| `--max-clients <n>` | `16` | maximum simultaneous clients |
| `--token <secret>` | - | shared secret on the command line (visible in the process list) |
| `--token-file <path>` | `token.txt` | file holding the shared secret |
| `--dry-run` | off | log what each command would do instead of doing it |

`--dry-run` is useful for a demo or a test run: nothing is opened, launched or
shut down, and every command answers `+OK dry-run: ...`.

## Protocol

Line-based text over TCP, one command per line, replies start with `+OK` or
`-ERR`. A multi-line reply ends with `+OK end`.

```
$ telnet 192.168.1.10 8000
+OK Remote PC Control Server 1.0 - AUTH <token> required, then HELP
AUTH 6Zk...your-token
+OK authenticated
help
+OK commands:
  google                   open Google in the default browser
  ...
  power off                shut the computer down
+OK end
youtube
+OK opened https://www.youtube.com
rm -rf /
-ERR unknown command 'rm'
quit
+OK bye
```

## Commands

Everything on this list is whitelisted; anything else is rejected.

| Command | Action |
| --- | --- |
| `google`, `youtube`, `github`, `linkedin`, `facebook`, `amazon`, `chatgpt` | open the site in the default browser |
| `vscode` | launch Visual Studio Code |
| `visual studio` | launch Visual Studio 2022 |
| `chrome`, `edge` | launch the browser |
| `whatsapp`, `telegram`, `discord` | launch the app |
| `alarm` | open the Windows Clock app |
| `obs` | launch OBS Studio |
| `pes19` | launch PES 2019 |
| `power off` | shut the computer down |
| `help` | list the whitelisted commands |
| `stats` | server counters (connections, commands, auth failures) |
| `quit` | close the connection |

Application paths are listed in `src/command.cpp`. If an app is installed
somewhere else, edit its entry there; the server reports which paths it tried
when it cannot launch something.

## Security notes

- A token is mandatory. There is no default and the server will not start
  without one.
- Tokens are compared in constant time, so a wrong guess does not reveal how
  many characters were correct.
- Three failed attempts close the connection. Nothing except `AUTH` and `quit`
  is accepted before a successful login.
- Client input is only ever used as a key into the command table. It is never
  concatenated into a shell command, so command injection has nothing to inject
  into.
- `token.txt` is in `.gitignore`. Do not commit it, and do not reuse a password.
- **There is no TLS.** The token and the commands travel in clear text, so run
  this on a trusted LAN (or over a VPN), never on a public network.
- `power off` really shuts the machine down. Remove it from the registry if you
  do not want that reachable over the network.

## Tests

```bash
cmake --build build
python3 tests/smoke_test.py build/rpc_server   # or: ctest --test-dir build --output-on-failure
```

The test starts the server in `--dry-run` mode on a free port and checks the
login flow, the whitelist, the line-length guard, eight clients running at the
same time, and a clean shutdown.

## Docs

`docs/ARCHITECTURE.md` explains the threading model, the authentication flow and
the whitelist in detail.
