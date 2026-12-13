"""Exercise a dedicated running bFoundry instance at the title screen."""

import argparse
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import unittest
from unittest.mock import patch


CLIENT = Path(__file__).resolve().parents[1] / "tools" / "debug-client.py"
request = runpy.run_path(str(CLIENT))["request"]


class DebugSession(unittest.TestCase):
    def query(self, command, expected=200, **arguments):
        status, result = request(self.port, command, arguments)
        self.assertEqual(status, expected, (command, result))
        if expected == 200 and isinstance(result, dict):
            self.assertTrue(result.get("ok", True), (command, result))
        return result

    def wait(self, command):
        output = subprocess.check_output(
            [sys.executable, str(CLIENT), "--port", str(self.port), "--wait",
             command, f"thread={self.thread}"],
            timeout=8,
        )
        return json.loads(output)

    def test_credentials(self):
        token = os.environ["BRUNNER_DEBUG_TOKEN"]
        wrong = ("a" if token[0] != "a" else "b") + token[1:]
        with patch.dict(os.environ, BRUNNER_DEBUG_TOKEN=wrong):
            self.query("status", expected=401)
        self.assertEqual(self.query("status")["api"], 1)

    def test_running(self):
        self.assertTrue(self.query("mission")["front_end"])
        self.assertTrue(self.query("missions"))
        self.assertTrue(self.query("settings"))
        self.assertTrue(self.query("blocks")["entries"])
        self.query("memory", expected=400, address=0xFFFFFFFF, bytes=2)
        self.query("code", expected=400, address=-1)

    def test_permissions(self):
        status = self.query("status")
        if not status["write"]:
            self.query("pause", expected=403)
            self.query("option", expected=403)
            self.query("experiment", expected=403)
            self.query("invalidate", expected=403)
            return
        if self.thread is None:
            self.skipTest("pass --exercise-thread to step a dedicated test instance")
        self.assertTrue(status["debugger"])
        threads = self.query("threads")
        self.assertIn(self.thread, [thread["id"] for thread in threads])
        self.assertTrue(all(thread["state"] == "running" for thread in threads))
        self.assertFalse(self.query("breakpoints"))
        try:
            self.query("pause")
            paused = self.wait("pause")
            self.assertEqual(paused["thread"], self.thread)
            self.assertEqual(paused["reason"], "pause")
            self.assertEqual(len(paused["xmm"]), 8)
            address = paused["eip"]
            self.assertTrue(self.query("code", address=address, count=1))
            self.assertTrue(self.query("memory", address=address, bytes=1)["bytes"])
            self.query("mission", expected=503)
            self.query("system")
            scope = dict(address=address, thread=self.thread)
            self.query("breakpoint", enabled=True, **scope)
            try:
                self.assertIn(scope, self.query("breakpoints"))
            finally:
                self.query("breakpoint", enabled=False, **scope)
            stepped = self.wait("step")
            self.assertGreater(stepped["sequence"], paused["sequence"])
            self.assertEqual(stepped["reason"], "step")
        finally:
            self.query("resume")
        self.assertTrue(self.query("mission")["front_end"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--exercise-thread", type=int, help="pause all, step the specified guest thread once, then resume all")
    args = parser.parse_args()
    DebugSession.port = args.port
    DebugSession.thread = args.exercise_thread
    unittest.main(argv=[sys.argv[0]])
