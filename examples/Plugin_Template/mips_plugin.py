"""
mips_plugin.py - write a MIPS host plugin in Python.

A plugin is a program that looks like a MIPS system to the MIPS host app. The
host connects to it over TCP, and control panels read and set its values with
commands, the same way they do with a MIPS. See example_plugin.py and README.md.

    from mips_plugin import Plugin, Refused

    plugin = Plugin("MYDEV", "My plugin", "1.0 Jan 2, 2027")

    @plugin.command("GVAL", "Value")
    def get_value():
        return 12.5

    @plugin.command("SVAL", "Set the value, 0 to 100")
    def set_value(text):
        value = plugin.number(text, 0, 100)
        ...

    plugin.run()

Needs Python 3.8 or later and nothing else.
Copyright 2027 GAA Custom Electronics, LLC.
"""
import argparse
import inspect
import math
import os
import re
import select
import socketserver
import threading
import time
import traceback

__version__ = "1.0"     # of this library. The master copy is in the MIPS_QT6 repository.

ACK, NAK = b"\x06", b"\x15?\r\n"


class Refused(Exception):
    """Raise this in a command to refuse it. The text is the reason, see GMSG."""


class Plugin:
    """The commands of a plugin, and the TCP server the MIPS host connects to.

    Commands and "every" functions never run at the same time, so they can share
    variables. Each must be quick: the host waits only 1 second for a reply. For a
    slow device use your own thread, and hold plugin.lock while you change what the
    commands read.
    """

    def __init__(self, name, title, version, port=2015, clock=time.monotonic, log=None):
        self.name = self.check_name(name)
        self.title, self.version, self.port = title, version, port
        self.clock = clock
        self.log = log or (lambda text: print(time.strftime("%H:%M:%S ") + text, flush=True))
        self.lock = threading.RLock()
        self.message = "OK"             # the last event or refusal
        self.last_command = clock()     # when the last command came in
        self.commands = {}              # name: (fewest args, most args, function, help)
        self.periodic = []              # (seconds, function)
        self.parser = argparse.ArgumentParser(description=title)
        self.parser.add_argument("--name", type=self.check_name, default=name,
                                 help=f"name panels use for it, default {name}")
        self.parser.add_argument("--port", type=int, default=port,
                                 help=f"TCP port, default {port}")
        self.parser.add_argument("--host", default="127.0.0.1", help="address to listen on; "
                                 "0.0.0.0 lets other computers connect, default this one only")
        self.args = None
        self.add("GVER", lambda: f"{self.title}, version {self.version}", "Version")
        self.add("GNAME", lambda: self.name, "Name")
        self.add("GMSG", lambda: self.message, "Last event or reason for a refusal")
        self.add("GCMDS", self.list_commands, "List the commands")

    # ---- for your plugin -------------------------------------------------------
    def command(self, name, help=""):
        """Decorator: run this function when the host sends the command."""
        def register(function):
            self.add(name, function, help)
            return function
        return register

    def every(self, seconds):
        """Decorator: run this function again and again, for example to read a device."""
        def register(function):
            self.periodic.append((seconds, function))
            return function
        return register

    def add(self, name, function, help=""):
        """Register a command. Its arguments are the function's, always as text.

        Return a value to send it. Return nothing for a plain "done" (ACK).
        """
        if not re.fullmatch(r"[A-Z][A-Z0-9]*", name):
            raise ValueError(f"{name!r}: use capital letters and digits for a command")
        params = inspect.signature(function).parameters.values()
        most = len(params)
        fewest = sum(p.default is p.empty for p in params)
        self.commands[name] = (fewest, most, function, help)

    def note(self, text):
        """Log an event, and make it the message that GMSG returns."""
        self.message = text
        self.log(text)

    def idle(self):
        """Seconds since the last command, to turn things off if the host is gone."""
        return self.clock() - self.last_command

    @staticmethod
    def number(text, low, high):
        """The text as a number, refused if it isn't one from low to high."""
        try:
            value = float(text)
        except ValueError:
            raise Refused(f"'{text}' is not a number") from None
        if not math.isfinite(value) or not low <= value <= high:
            raise Refused(f"{text} is outside {low:g} to {high:g}")
        return value

    @staticmethod
    def boolean(text):
        """TRUE or ON, FALSE or OFF as True or False. Anything else is refused."""
        value = {"TRUE": True, "ON": True, "FALSE": False, "OFF": False}.get(text.upper())
        if value is None:
            raise Refused(f"'{text}' is not TRUE or FALSE")
        return value

    def parse(self):
        """Read the command line. Add your own options to plugin.parser before this."""
        self.args = self.parser.parse_args()
        self.name = self.args.name
        return self.args

    def run(self):
        """Serve the host until Ctrl-C."""
        args = self.args or self.parse()
        try:
            server = self.server(args.host, args.port)
        except OSError as e:
            self.parser.exit(1, f"Can't use port {args.port}: {e}\n")
        stop = threading.Event()
        for seconds, function in self.periodic:
            threading.Thread(target=self.repeat, args=(stop, seconds, function),
                             daemon=True).start()
        self.log(f"{self.title}, version {self.version} (mips_plugin {__version__})")
        self.log(f"{self.name} is at {args.host}:{args.port}. Ctrl-C to stop.")
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            self.log("Stopped")
        finally:
            stop.set()
            server.server_close()

    # ---- the rest is used by the above --------------------------------------------
    @staticmethod
    def check_name(name):
        # A "_" or "," in a name would not survive the control panel's cfg file
        if not re.fullmatch(r"[A-Za-z0-9.-]+", name):
            raise argparse.ArgumentTypeError(
                f"{name!r}: use only letters, digits, '-' and '.' in a name")
        return name

    def list_commands(self):
        return "\r\n".join(f"{name}, {entry[3]}" for name, entry in self.commands.items())

    def unknown(self, name, args):
        """Called for a command that is not registered. Override to add more."""
        raise Refused(f"Unknown command {name}")

    def execute(self, line):
        """Run one command line. Returns the reply, or b"" for a blank line."""
        line = line.strip()
        if not line:
            return b""
        name, *args = [part.strip() for part in line.split(",")]
        name = name.upper()
        with self.lock:
            self.last_command = self.clock()
            try:
                if name in self.commands:
                    fewest, most, function, _ = self.commands[name]
                    if not fewest <= len(args) <= most:
                        raise Refused(f"{name}: wrong number of arguments")
                    reply = function(*args)
                else:
                    reply = self.unknown(name, args)
            except Refused as e:
                # Failed reads, and the host trying MIPS commands, are not worth a message
                if name in self.commands and name[0] != "G":
                    self.note(str(e))
                return NAK
            except Exception as e:      # a bug in one command must not stop the plugin
                traceback.print_exc()
                self.note(f"{name} failed: {e}")
                return NAK
        if isinstance(reply, bool):
            reply = "TRUE" if reply else "FALSE"
        elif isinstance(reply, float):
            reply = f"{reply:.6g}"
        return ACK + ("" if reply is None else str(reply)).encode("latin-1", "replace") + b"\r\n"

    def repeat(self, stop, seconds, function):
        last = None
        while not stop.wait(seconds):
            try:
                with self.lock:
                    function()
                last = None
            except Exception as e:
                if str(e) != last:      # once, not every time
                    traceback.print_exc()
                    self.note(f"{function.__name__} failed: {e}")
                last = str(e)

    def server(self, host, port):
        plugin = self

        class Handler(socketserver.BaseRequestHandler):
            def handle(self):
                plugin.log(f"{self.client_address[0]} connected")
                data = b""
                try:
                    while True:
                        more = self.request.recv(4096)
                        if not more:
                            break
                        data += more
                        while b"\n" in data:
                            line, data = data.split(b"\n", 1)
                            reply = plugin.execute(line.decode("latin-1"))
                            # At a system shutdown, MIPS host versions before 2.25-dev note 32 send
                            # SMOD,LOC together with the next command and take this reply
                            # for the other's. So don't reply if more has come with it.
                            if line.upper().startswith(b"SMOD") and (
                                    data or select.select([self.request], [], [], 0.05)[0]):
                                continue
                            self.request.sendall(reply)
                        if len(data) > 10000:
                            break
                except OSError:
                    pass
                plugin.log(f"{self.client_address[0]} disconnected")

        class Server(socketserver.ThreadingTCPServer):
            # On Windows this option would let two plugins share a port
            allow_reuse_address = os.name != "nt"
            daemon_threads = True

        return Server((host, port), Handler)
