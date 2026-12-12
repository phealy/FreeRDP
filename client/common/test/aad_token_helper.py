#!/usr/bin/env python3
"""Local-only fixture for the real FreeRDP helper transport."""

import json
import fcntl
import os
import sys
import time


args = dict(arg.split("=", 1) for arg in sys.argv[1:])
reader = os.fdopen(int(args["--cmdInFd"][1:], 16), "r")
writer = os.fdopen(int(args["--cmdOutFd"][1:], 16), "w")
mode = os.environ["FREERDP_AAD_TEST_MODE"]
with open(os.environ["FREERDP_AAD_TEST_EVENTS"], "a") as events:
    for line in reader:
        request = json.loads(line)
        method = request["method"]
        events.write(method + "\n")
        events.flush()
        response = {"jsonrpc": "2.0", "id": request.get("id")}
        if method == "hello":
            result = {"protocol_version": 1}
            if mode != "legacy":
                result["capabilities"] = {"acquire_token": mode != "false-capability"}
            if mode == "string-capability":
                result["capabilities"]["acquire_token"] = "true"
            if mode == "blocked-write" and hasattr(fcntl, "F_SETPIPE_SZ"):
                fcntl.fcntl(reader.fileno(), fcntl.F_SETPIPE_SZ, 4096)
            response["result"] = result
        elif method == "acquire_token":
            params = request["params"]
            assert params["scope"] == "encoded-host-scope"
            assert params["req_cnf"] in ("first-key", "second-key")
            assert params["timeout_ms"] == 120000
            if mode == "crash":
                sys.exit(0)
            if mode == "malformed":
                writer.write("not-json\n")
                writer.flush()
                sys.exit(0)
            if mode in ("hang", "deadline"):
                time.sleep(300)
            if mode == "oversized":
                writer.write("x" * 65537 + "\n")
                writer.flush()
                continue
            if mode in ("unavailable", "cancelled", "unknown-method"):
                message = "user_cancelled" if mode == "cancelled" else "unavailable"
                response["error"] = {"code": -32601 if mode == "unknown-method" else 1,
                                     "message": message}
            else:
                result = {"scope": params["scope"], "req_cnf": params["req_cnf"],
                          "access_token": "prototype-host-token"}
                if mode == "wrong-scope":
                    result["scope"] = "other-scope"
                elif mode == "stale-key":
                    result["req_cnf"] = "old-key"
                elif mode == "empty":
                    result["access_token"] = ""
                elif mode == "wrong-type":
                    result["access_token"] = 42
                elif mode == "missing":
                    del result["access_token"]
                response["result"] = result
        elif method == "navigate":
            response["error"] = {"code": 1, "message": "user_cancelled"}
        elif method == "shutdown":
            response["result"] = None
        elif method == "exit":
            break
        else:
            raise AssertionError(method)
        data = json.dumps(response) + "\n"
        if mode == "fragmented" and method == "acquire_token":
            writer.write('{"jsonrpc":"2.0","id":0,"result":{}}\n')
            writer.flush()
            for char in data:
                writer.write(char)
                writer.flush()
        else:
            writer.write(data)
            writer.flush()
        if method == "hello" and mode == "blocked-write":
            time.sleep(300)
