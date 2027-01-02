"""A Nostr relay for tests, on this PC only: passes events of the kinds Silta360 uses on to whoever subscribed.

    python relay.py PORT CERTIFICATE KEY LOG [REASON [TIMES [SECONDS]]]

With a REASON it closes the first TIMES subscriptions SECONDS after each was made, as real relays sometimes do.
The LOG gets a line for each subscription made and closed.
"""
import asyncio
import base64
import hashlib
import json
import ssl
import sys

port, certificate, key, log = int(sys.argv[1]), sys.argv[2], sys.argv[3], open(sys.argv[4], "w", encoding="utf-8")
reason = sys.argv[5] if len(sys.argv) > 5 else ""
closings = int(sys.argv[6]) if len(sys.argv) > 6 else 1
after = float(sys.argv[7]) if len(sys.argv) > 7 else 1
clients = {}  # A connection's writer to its subscriptions: the id to the filter.


def note(text):
    print(text, file=log, flush=True)


def send(writer, message):
    data = json.dumps(message).encode()
    size = bytes([len(data)]) if len(data) < 126 else b"\x7e" + len(data).to_bytes(2, "big")
    writer.write(b"\x81" + size + data)


async def frame(reader):
    first, second = await reader.readexactly(2)
    size = second & 127
    if size > 125:
        size = int.from_bytes(await reader.readexactly(2 if size == 126 else 8), "big")
    mask = await reader.readexactly(4)
    data = await reader.readexactly(size)
    return first & 15, bytes(b ^ mask[i % 4] for i, b in enumerate(data))


def wanted(filters, event):
    tags = {(t[0], t[1]) for t in event["tags"] if len(t) > 1}
    return event["kind"] in filters["kinds"] and all(
        any((name[1:], value) in tags for value in values) for name, values in filters.items() if name[0] == "#")


async def close_later(writer, name):
    await asyncio.sleep(after)
    if clients.get(writer, {}).pop(name, None):
        note(f"closed {name}")
        send(writer, ["CLOSED", name, reason])


async def client(reader, writer):
    global closings
    try:
        head = (await reader.readuntil(b"\r\n\r\n")).decode()
        nonce = next(l.split(":", 1)[1].strip() for l in head.split("\r\n") if l.lower().startswith("sec-websocket-key:"))
        accept = base64.b64encode(hashlib.sha1((nonce + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest())
        writer.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
        clients[writer] = {}
        while True:
            kind, data = await frame(reader)
            if kind == 8:
                break
            if kind == 9:
                writer.write(b"\x8a" + bytes([len(data)]) + data)
            if kind != 1:
                continue
            message = json.loads(data)
            if message[0] == "REQ":
                clients[writer][message[1]] = message[2]
                note(f"subscribed {message[1]}")
                send(writer, ["EOSE", message[1]])
                if reason and closings:
                    closings -= 1
                    asyncio.ensure_future(close_later(writer, message[1]))
            elif message[0] == "EVENT":
                send(writer, ["OK", message[1]["id"], True, ""])
                for other, subscriptions in clients.items():
                    for name, filters in subscriptions.items():
                        if wanted(filters, message[1]):
                            send(other, ["EVENT", name, message[1]])
    except (asyncio.IncompleteReadError, ConnectionError, ssl.SSLError):
        pass
    finally:
        clients.pop(writer, None)
        writer.close()


async def main():
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certificate, key)
    async with await asyncio.start_server(client, "127.0.0.1", port, ssl=context) as server:
        await server.serve_forever()


asyncio.run(main())
