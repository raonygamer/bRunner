#!/usr/bin/env python3
"""Issue one authenticated command to bFoundry's local debugger."""

import argparse
import http.client
import json
import os
import re
import sys
import time


def value(text):
    """Accept JSON, unquoted words and hexadecimal addresses."""
    if text.lower().startswith("0x"):
        return int(text, 16)
    try:
        return json.loads(text)
    except json.JSONDecodeError:
        if not text or text[0] in '[{"':
            raise ValueError("invalid JSON argument") from None
        return text


def request(port, command, arguments, timeout=3.0):
    """Return the HTTP status and decoded result without retrying a mutation."""
    if not re.fullmatch(r"[a-z][a-z0-9-]*(\.[a-z][a-z0-9-]*)?", command) or not 1 <= port <= 65535:
        raise ValueError("invalid command or port")
    token = os.environ.get("BRUNNER_DEBUG_TOKEN", "")
    if not 32 <= len(token) <= 256 or any(not 33 <= ord(c) <= 126 for c in token):
        raise ValueError("set BRUNNER_DEBUG_TOKEN to the same 32–256 printable ASCII characters as bRunner")
    body = json.dumps(arguments, allow_nan=False, separators=(",", ":")).encode()
    if len(body) > 8192:
        raise ValueError("command exceeds 8192 bytes")
    headers = {"Content-Type": "application/json", "Authorization": "Bearer " + token}
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
    try:
        connection.request("POST", "/v1/" + command, body, headers)
        response = connection.getresponse()
        return response.status, json.load(response)
    finally:
        connection.close()


def wait_for_stop(port, thread):
    """Read a stop without blocking the listener or issuing another step."""
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        status, threads = request(port, "threads", {})
        if status != 200:
            return status, threads
        for entry in threads:
            if entry["state"] == "paused" and (not thread or entry["id"] == thread):
                return request(port, "snapshot", {"thread": entry["id"]})
        time.sleep(0.03)
    raise TimeoutError("no stop within 3 seconds, check threads before retrying")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Example: debug-client.py --port 8765 code address=0x2bab7 count=4",
    )
    parser.add_argument("--port", required=True, type=int, help="bRunner --debug-http port")
    parser.add_argument("--wait", action="store_true", help="after pause or step, wait for a stop and print its registers")
    parser.add_argument("command", help="status, threads, pause, snapshot, step, resume, mission, system, …")
    parser.add_argument("arguments", nargs="*", metavar="key=value", help="word, hex address or JSON value")
    args = parser.parse_args()
    if args.wait and args.command not in ("pause", "step"):
        parser.error("--wait requires pause or step")
    payload = {}
    try:
        for item in args.arguments:
            key, separator, raw = item.partition("=")
            if not separator or not key or key in payload:
                parser.error("expected unique key=value arguments")
            payload[key] = value(raw)
        status, result = request(args.port, args.command, payload)
        if args.wait and status == 200 and result.get("ok"):
            status, result = wait_for_stop(args.port, payload.get("thread"))
    except (ValueError, OSError, http.client.HTTPException) as error:
        print(f"debugger: {error}", file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2, ensure_ascii=False))
    if status == 202:
        return 3
    if status != 200 or (isinstance(result, dict) and result.get("ok") is False):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
