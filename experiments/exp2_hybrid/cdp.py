#!/usr/bin/env python3
"""cdp.py PORT JS -- run JS in the first page of the headless Chromium listening on 127.0.0.1:PORT, print the result.
Used by the app scenarios (apps.sh) to see what a page is doing (joined the call? video playing?)."""
import asyncio, json, sys, urllib.request, websockets
async def main():
    port, js = sys.argv[1], sys.argv[2]
    pages = [p for p in json.load(urllib.request.urlopen(f"http://127.0.0.1:{port}/json")) if p["type"] == "page"]
    async with websockets.connect(pages[0]["webSocketDebuggerUrl"], max_size=None) as ws:
        await ws.send(json.dumps({"id": 1, "method": "Runtime.evaluate", "params": {"expression": js, "returnByValue": True, "awaitPromise": True}}))
        while True:
            m = json.loads(await ws.recv())
            if m.get("id") == 1: print(json.dumps(m["result"].get("result", m["result"]).get("value", m["result"]))); return
asyncio.run(main())
