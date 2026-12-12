# Architecture

This document describes how the server is put together: the threading model,
the shared state, the authentication flow and the command whitelist.

## 1. What the server does

The server listens on a TCP port. A client connects, proves it knows the shared
token, and then sends command names. Each command name maps to one fixed action
on the host: open a URL, launch a program, shut the machine down.

```
client  ──TCP──▶  accept loop  ──spawns──▶  session thread  ──▶  command handler
                       │                          │
                       └── thread table ──────────┴──▶  Stats (one mutex)
```

## 2. Components

| File | Responsibility |
| --- | --- |
| `net.*` | Every platform socket call. Winsock2 on Windows, BSD sockets on POSIX. Nothing above this layer knows which one is in use. |
| `platform.*` | Every OS action: `open_url`, `launch`, `spawn_detached`, `shutdown_host`, `file_exists`, `home_directory`. |
| `server.*` | Creates the listening socket, runs the accept loop, keeps the worker table, performs the shutdown. |
| `session.*` | One connected client: read buffer, line protocol, authentication state, dispatch to the registry. |
| `command.*` | The whitelist: name → handler, plus the actions themselves. |
| `auth.*` | The token and its comparison. |
| `stats.*` | Counters shared by all threads, behind one mutex. |
| `logger.*` | Thread-safe log lines. |
| `main.cpp` | Arguments, startup order, signal handling. |

## 3. Threading model

- **Main thread** parses arguments, builds the token, the registry, the stats
  object and the server, then starts the accept thread. It then waits for
  Ctrl+C. It never touches a client socket.
- **Accept thread** (`Server::accept_loop`) waits for incoming connections with
  a 200 ms timeout (`net::wait_readable`), so it can also notice a shutdown
  request. For every accepted connection it creates a `Session` and starts a
  `std::thread` that calls `Session::run()`.
- **One thread per client.** A session thread blocks in `recv()` while its
  client is idle. That is fine for a personal tool with a handful of clients and
  keeps the code simple: each session's state is private to its thread, so no
  locking is needed inside a session.
- **Connection limit.** `--max-clients` (default 16) caps the number of live
  sessions. A connection over the limit gets `-ERR server busy, try again later`
  and is closed immediately.
- **Reaping.** Finished threads are joined by the accept loop when it next wakes
  up (`Server::reap_finished`). This is why the worker table holds
  `unique_ptr<Worker>` with a `joinable` `std::thread` and an atomic `done`
  flag: a thread cannot join itself, so somebody else has to do it.

### Shutdown sequence

1. Ctrl+C sets a `volatile sig_atomic_t` flag (a console handler on Windows).
2. The main thread sees the flag, calls `Server::stop()`.
3. `stop()` sets `running_ = false` and swaps the worker table out under its
   mutex.
4. Every session gets `Session::stop()`, which calls `shutdown()` on its socket.
   A blocked `recv()` returns immediately.
5. `stop()` joins every worker thread, then logs the final counters.
6. The accept loop sees `running_ == false`, closes the listening socket and
   returns; the main thread joins it and exits with code 0.

Nothing is detached and nothing is left running, so the process exits cleanly
and the integration test can assert on the exit code.

## 4. Shared state and locking

Three things are shared between threads:

| Shared thing | Protection |
| --- | --- |
| `Stats` (connections, commands, bytes, auth failures) | one `std::mutex` inside the class; every update takes `lock_guard` |
| Worker table (`workers_`) | `threads_mutex_` in `Server` |
| Shutdown flags (`running_`, `Session::stopped_`, `Worker::done`) | `std::atomic` |

Rules the code follows:

- A lock is held for the shortest possible time: `Stats` increments and returns
  a copy, it never formats output or writes to a socket while holding the mutex.
- `Stats::snapshot()` copies the whole counter set under the lock, so the
  `stats` reply is a consistent picture even while other threads are updating.
- No lock is held while blocking on I/O. `send_line()` is called without any
  lock, otherwise one slow client could stall every other client.
- There is no lock ordering problem because the only place that takes two locks
  takes them one after another, never nested.
- `Logger` has its own mutex so log lines from different threads do not
  interleave.

The counters are the reason the mutex exists: eight clients running at the same
time would otherwise lose increments (`++counter` is read-modify-write, not
atomic).

## 5. Authentication flow

```
client connects
      │
      ▼
server: "+OK ... AUTH <token> required, then HELP"     (nothing else is accepted)
      │
      ├── client sends "AUTH <token>"
      │         │
      │         ├── correct  ──▶ authenticated = true, counter++, "+OK authenticated"
      │         └── wrong    ──▶ counter++, "-ERR invalid token (N attempts left)"
      │                              after 3 failures: "-ERR too many failed
      │                              authentication attempts" and the socket closes
      │
      └── any other command ──▶ "-ERR authentication required"
```

Details:

- The token comes from `--token` or from the file named by `--token-file`
  (default `token.txt`). It is trimmed of trailing whitespace and refused if it
  is empty, so the server cannot start in an unauthenticated mode.
- `constant_time_equal()` compares the whole string even after the first
  mismatch. A normal `==` stops at the first wrong character, which leaks how
  much of a guess was correct; for a shared secret that is a real (if slow)
  attack.
- Authentication state lives in the `Session`, not in a global, so two clients
  cannot affect each other's login.
- Every attempt is counted in `Stats::auth_failures` and logged with the peer
  address.

## 6. Command whitelist

`CommandRegistry` is a `std::map<std::string, Entry>` built once at startup by
`build_default_registry()`. An `Entry` holds a usage string, a description and a
`std::function` handler.

Dispatch:

1. The line is trimmed and split into words.
2. `quit` / `exit` and `auth` are handled by the session itself.
3. Before login, everything else is refused.
4. After login: `help` and `stats` are handled by the session.
5. The **whole line** is tried as a command name first (so `power off` and
   `visual studio` work), then the first word is tried with the rest as
   arguments.
6. If the name is not in the map, the reply is `-ERR unknown command '<name>'`
   and the rejection counter goes up.

Why this stops command injection: the client's text is only ever a **map key**.
No handler builds a string out of user input, and nothing calls `system()`,
`popen()` or `CreateProcess` with client text. `platform::open_url` and
`platform::launch` take compile-time constants; the only variable part is the
command name used to pick which constant to run.

Argument handling: commands that take no arguments reject extras
(`google extra` → `-ERR 'google' takes no arguments`) instead of silently
ignoring them, so a client cannot smuggle a second word past the whitelist.

`--dry-run` swaps the handlers for ones that report what they would do. That is
what lets the integration test exercise the whole protocol on a machine where
opening windows would be a nuisance.

## 7. Protocol and limits

- One command per line, `\n` or `\r\n`.
- Maximum line length 512 bytes; a longer line is answered with
  `-ERR line too long` and the connection is closed. Without that limit a
  client could grow the read buffer without bound.
- Echoed text is filtered to printable characters before it is logged or
  repeated back.
- Replies are `+OK <text>` or `-ERR <text>`. Multi-line replies (`help`,
  `stats`) end with `+OK end`.

## 8. Build and run

See the README for the full command list. In short:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/rpc_server --port 8000 --token-file token.txt
```

`CMakeLists.txt` links `Threads::Threads` everywhere and `ws2_32` on Windows,
where Winsock also needs `WSAStartup` (done in `net::startup()` from `main`).

## 9. Known limitations

- **No TLS.** The token and the commands are plain text on the wire. Use it on a
  trusted LAN or through a VPN. Adding TLS would mean a dependency such as
  OpenSSL or a platform TLS socket.
- **No per-IP rate limiting.** A wrong token is limited to three attempts per
  connection, but a client can reconnect. A real deployment would add a delay
  per failed attempt and a blocklist.
- **The whitelist is fixed at compile time.** There is no config file for the
  command list; adding a command means editing `src/command.cpp` and rebuilding.
  That is deliberate: it keeps the set of reachable actions reviewable in the
  source.
- **Application paths are guesses.** `src/command.cpp` lists the usual install
  locations for each app. A different install path needs an edit there.
- **One command per line, no arguments.** The commands are single actions; there
  is no scripting, no file transfer and no shell.
