#!/usr/bin/env python3
"""Tests for mips_plugin.py and example_plugin.py.  Run:  python3 test_mips_plugin.py"""
import argparse
import socket
import threading
import time
import unittest

import example_plugin
from mips_plugin import Plugin, Refused


class Commands(unittest.TestCase):
    def setUp(self):
        self.p = Plugin("DEV", "Test", "1.0", log=lambda t: None)
        self.p.add("GINT", lambda: 5)
        self.p.add("GFLT", lambda: 0.1 + 0.2)
        self.p.add("GBOOL", lambda: False)
        self.p.add("GZERO", lambda: 0)
        self.p.add("SANY", lambda a, b="x": None)
        self.p.add("SBUG", lambda: 1 / 0)

        def no():
            raise Refused("not now")
        self.p.add("SNO", no)

    def test_replies(self):
        for line, reply in ((" gint \r", b"\x065\r\n"), ("GFLT", b"\x060.3\r\n"),
                            ("GBOOL", b"\x06FALSE\r\n"), ("GZERO", b"\x060\r\n"),
                            ("SANY,1", b"\x06\r\n"), ("SANY,1,2", b"\x06\r\n"),
                            ("SANY", b"\x15?\r\n"), ("SANY,1,2,3", b"\x15?\r\n"),
                            ("NOPE", b"\x15?\r\n"), ("", b""), ("GNAME", b"\x06DEV\r\n"),
                            ("GVER", b"\x06Test, version 1.0\r\n")):
            self.assertEqual(self.p.execute(line), reply, line)

    def test_refusal_and_bug_keep_it_running(self):
        self.assertEqual(self.p.execute("SNO"), b"\x15?\r\n")
        self.assertEqual(self.p.execute("GMSG"), b"\x06not now\r\n")
        import contextlib
        import io
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(self.p.execute("SBUG"), b"\x15?\r\n")
        self.assertIn(b"SBUG failed", self.p.execute("GMSG"))

    def test_numbers(self):
        self.assertEqual(self.p.number("1e1", 0, 10), 10)
        for bad in ("11", "-1", "nan", "inf", "x", ""):
            with self.assertRaises(Refused):
                self.p.number(bad, 0, 10)

    def test_names(self):
        for bad in ("A_B", "A,B", "A B", ""):
            with self.assertRaises(argparse.ArgumentTypeError):
                Plugin(bad, "t", "1")
        with self.assertRaises(ValueError):
            self.p.add("bad_name", lambda: 1)

    def test_example(self):
        x = example_plugin.plugin.execute
        self.assertEqual(x("SSETP,120"), b"\x06\r\n")
        self.assertEqual(x("SOUT,TRUE"), b"\x15?\r\n")
        self.assertEqual(x("SMODE,FAST"), b"\x06\r\n")
        self.assertEqual(x("SOUT,TRUE"), b"\x06\r\n")
        for _ in range(200):
            example_plugin.update()
        self.assertEqual(x("GTEMP"), b"\x06120\r\n")
        x("SCOOL")


class Network(unittest.TestCase):
    def setUp(self):
        self.p = Plugin("DEV", "Test", "1.0", log=lambda t: None)
        self.s = self.p.server("127.0.0.1", 0)
        threading.Thread(target=self.s.serve_forever, daemon=True).start()
        self.c = socket.create_connection(self.s.server_address, 2)
        self.f = self.c.makefile("rb")

    def tearDown(self):
        self.f.close()
        self.c.close()
        self.s.shutdown()
        self.s.server_close()

    def test_split_and_joined_lines(self):
        self.c.sendall(b"GNA")
        time.sleep(0.05)
        self.c.sendall(b"ME\nGNAME\r\n\nGVER\n")
        self.assertEqual([self.f.readline() for _ in range(3)],
                         [b"\x06DEV\r\n"] * 2 + [b"\x06Test, version 1.0\r\n"])

    def test_smod(self):
        """Alone it gets a reply. Sent with another command, only the other one does."""
        self.c.sendall(b"SMOD,LOC\n")
        self.assertEqual(self.f.readline(), b"\x15?\r\n")
        self.c.sendall(b"SMOD,LOC\nGNAME\n")
        self.assertEqual(self.f.readline(), b"\x06DEV\r\n")

    def test_two_clients(self):
        with socket.create_connection(self.s.server_address, 2) as other:
            other.sendall(b"GNAME\n")
            self.assertEqual(other.makefile("rb").readline(), b"\x06DEV\r\n")
            self.c.sendall(b"GNAME\n")
            self.assertEqual(self.f.readline(), b"\x06DEV\r\n")


if __name__ == "__main__":
    unittest.main()
