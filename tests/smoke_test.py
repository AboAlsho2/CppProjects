#!/usr/bin/env python3
"""Integration test for the Remote PC Control Server.

Starts the real server binary on a free port in --dry-run mode and drives it
over TCP: authentication, the command whitelist, and several clients running at
the same time (the multithreading and shared-state part).

Usage: python3 tests/smoke_test.py path/to/rpc_server
"""

import os
import re
import signal
import socket
import subprocess
import sys
import threading
import time

TOKEN = "test-token-0123456789abcdef"
failures = []


def check(condition, description, detail=""):
    if condition:
        print("  ok   " + description)
    else:
        print("  FAIL " + description + ((" -> " + detail) if detail else ""))
        failures.append(description)


class Client:
    def __init__(self, port, timeout=5.0):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        self.buffer = b""
        self.greeting = self.read_line()

    def send(self, text):
        self.sock.sendall(text.encode() + b"\r\n")

    def read_line(self):
        while b"\r\n" not in self.buffer:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("connection closed")
            self.buffer += chunk
        line, self.buffer = self.buffer.split(b"\r\n", 1)
        return line.decode(errors="replace")

    def command(self, text):
        """Sends one command and reads until the server's terminator."""
        self.send(text)
        lines = [self.read_line()]
        if lines[0].startswith("+OK") and lines[0].rstrip().endswith(":"):
            while True:
                line = self.read_line()
                lines.append(line)
                if line == "+OK end":
                    break
        return lines

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def wait_for_port(process):
    pattern = re.compile(r"listening on [0-9.]+:(\d+)")
    deadline = time.time() + 10
    while time.time() < deadline:
        line = process.stdout.readline()
        if not line:
            if process.poll() is not None:
                raise SystemExit("server exited before it started listening")
            continue
        match = pattern.search(line)
        if match:
            return int(match.group(1))
    raise SystemExit("server did not report a listening port")


def main():
    binary = sys.argv[1] if len(sys.argv) > 1 else "build/rpc_server"
    if not os.path.exists(binary):
        raise SystemExit("server binary not found: " + binary)

    process = subprocess.Popen(
        [binary, "--port", "0", "--bind", "127.0.0.1", "--token", TOKEN, "--dry-run"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    port = wait_for_port(process)

    try:
        print("authentication")
        client = Client(port)
        check("AUTH" in client.greeting, "greeting asks for authentication", client.greeting)

        reply = client.command("google")[0]
        check(reply.startswith("-ERR authentication required"),
              "command before login is refused", reply)

        reply = client.command("help")[0]
        check(reply.startswith("-ERR authentication required"),
              "help before login is refused", reply)

        reply = client.command("AUTH wrong-token")[0]
        check(reply.startswith("-ERR invalid token"), "wrong token is refused", reply)

        client.command("AUTH wrong-token")
        reply = client.command("AUTH wrong-token")[0]
        check("too many failed" in reply, "third wrong token ends the session", reply)
        closed = False
        try:
            client.read_line()
        except (ConnectionError, OSError):
            closed = True
        check(closed, "connection closed after failed logins")
        client.close()

        print("authenticated session")
        client = Client(port)
        reply = client.command("AUTH " + TOKEN)[0]
        check(reply.startswith("+OK authenticated"), "correct token authenticates", reply)

        lines = client.command("help")
        text = "\n".join(lines)
        check("google" in text and "power off" in text, "help lists the whitelisted commands")
        check(lines[-1] == "+OK end", "help block is terminated", lines[-1])

        reply = client.command("rm -rf /")[0]
        check(reply.startswith("-ERR unknown command"), "unknown command is refused", reply)

        reply = client.command("google; rm -rf /")[0]
        check(reply.startswith("-ERR unknown command"), "shell syntax is not a command", reply)

        reply = client.command("google extra")[0]
        check(reply.startswith("-ERR") and "takes no arguments" in reply,
              "extra arguments are rejected", reply)

        reply = client.command("google")[0]
        check(reply.startswith("+OK dry-run"), "whitelisted command runs", reply)

        reply = client.command("power off")[0]
        check(reply.startswith("+OK dry-run"), "multi-word command name works", reply)

        reply = client.command("visual studio")[0]
        check(reply.startswith("+OK dry-run"), "second multi-word command works", reply)

        reply = client.command("power off now")[0]
        check(reply.startswith("-ERR unknown command"), "trailing words are not accepted", reply)

        reply = client.command("QUIT")[0]
        check(reply.startswith("+OK bye"), "quit closes the session", reply)
        client.close()

        print("line length guard")
        client = Client(port)
        client.command("AUTH " + TOKEN)
        client.send("x" * 900)
        reply = client.read_line()
        check("line too long" in reply, "overlong line is rejected", reply)
        client.close()

        print("concurrency (shared state under load)")
        errors = []
        barrier = threading.Barrier(8)

        def worker(index):
            try:
                local = Client(port)
                local.command("AUTH " + TOKEN)
                barrier.wait(timeout=10)
                for _ in range(20):
                    reply = local.command("stats")[0]
                    if not reply.startswith("+OK stats"):
                        errors.append(reply)
                    reply = local.command("google")[0]
                    if not reply.startswith("+OK"):
                        errors.append(reply)
                local.close()
            except Exception as error:  # noqa: BLE001 - report any failure
                errors.append(repr(error))

        threads = [threading.Thread(target=worker, args=(i,)) for i in range(8)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(timeout=60)
        check(not errors, "8 concurrent clients x 40 commands", str(errors[:3]))

        time.sleep(0.5)
        client = Client(port)
        client.command("AUTH " + TOKEN)
        stats = "\n".join(client.command("stats"))
        check("active_connections=1" in stats, "closed sessions are counted out", stats)
        executed = int(re.search(r"commands_executed=(\d+)", stats).group(1))
        check(executed >= 160, "every command was counted exactly once", stats)
        per_command = sum(int(value) for value in re.findall(r"command\.[a-z ]+=(\d+)", stats))
        check(per_command == executed, "per-command counters add up", stats)
        check("command.google=162" in stats, "per-command counter for google", stats)
        check("auth_failures=3" in stats, "auth failures are counted", stats)
        client.close()

    finally:
        print("shutdown")
        process.send_signal(signal.SIGINT)
        try:
            output, _ = process.communicate(timeout=15)
        except subprocess.TimeoutExpired:
            process.kill()
            output, _ = process.communicate()
            check(False, "server exits on Ctrl+C")
        check(process.returncode == 0, "clean exit code", str(process.returncode))
        check("stopped after" in output, "shutdown joined the worker threads")

    print()
    if failures:
        print(str(len(failures)) + " check(s) failed")
        return 1
    print("all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
