#!/usr/bin/env python3
"""
Pi Engine AI MCP Bridge (stdio JSON-RPC 2.0 <-> live PiEngine.exe HTTP MCP server).
Usage in any MCP client config (Antigravity / Claude Desktop / Cursor):
  {
    "mcpServers": {
      "pi-engine": {
        "command": "python",
        "args": ["<path-to-PiEngine>/Tools/pi_mcp_server.py"]
      }
    }
  }
Optional env var: PI_MCP_URL (default http://127.0.0.1:17788/mcp)
"""
import json
import os
import sys
import urllib.request

MCP_URL = os.environ.get("PI_MCP_URL", "http://127.0.0.1:17788/mcp")


def forward(msg: dict) -> dict:
    data = json.dumps(msg).encode("utf-8")
    req = urllib.request.Request(
        MCP_URL,
        data=data,
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except Exception as exc:
        return {
            "jsonrpc": "2.0",
            "id": msg.get("id"),
            "error": {
                "code": -32000,
                "message": f"Cannot reach live PiEngine.exe MCP server at {MCP_URL}: {exc}",
            },
        }


def main() -> None:
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except Exception:
            continue
        if "id" not in msg:
            # Notification — forward without expecting reply
            forward(msg)
            continue
        reply = forward(msg)
        sys.stdout.write(json.dumps(reply) + "\n")
        sys.stdout.flush()


if __name__ == "__main__":
    main()
