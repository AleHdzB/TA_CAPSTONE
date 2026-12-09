#!/usr/bin/env python3
"""Manual end-to-end check for RB-01 local rejection (no authorizer involved).

Build first:  cmake -S . -B build-test -DBUILD_TESTING=ON && cmake --build build-test -j2
Then run:     python3 tests/e2e_rb01_check.py
"""
import os
import signal
import socket
import struct
import subprocess
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GATEWAY = os.path.join(REPO, "build-test", "gateway")
LISTEN = ("127.0.0.1", 18500)
AUTH = ("127.0.0.1", 18501)
FIXED = {3: 6, 4: 12, 11: 6, 13: 4, 14: 4, 37: 12, 39: 2, 41: 8, 42: 15}


def frame(payload: bytes) -> bytes:
    return struct.pack(">H", len(payload)) + payload


def request(mti: str, mmdd: str, yymm: str) -> bytes:
    fields = {
        2: "16" + "4111111111111111",  # LLVAR prefix + synthetic Luhn-valid PAN
        3: "000000",
        4: "000000001000",
        11: "123456",
        13: mmdd,
        14: yymm,
        37: "123456789012",
        41: "TERM0001",
        42: "MERCHANT0000001",
    }
    bits = 0
    for de in fields:
        bits |= 1 << (64 - de)
    payload = mti + format(bits, "016X")
    for de in sorted(fields):
        payload += fields[de]
    return payload.encode()


def de39(payload: bytes) -> str:
    text = payload.decode()
    bitmap = int(text[4:20], 16)
    cursor = 20
    value = ""
    for de in range(2, 40):
        if bitmap & (1 << (64 - de)):
            width = FIXED[de]
            field = text[cursor:cursor + width]
            cursor += width
            if de == 39:
                value = field
    return value


def read_frame(conn: socket.socket) -> bytes:
    header = conn.recv(2)
    if len(header) != 2:
        return b""
    length = struct.unpack(">H", header)[0]
    body = b""
    while len(body) < length:
        part = conn.recv(length - len(body))
        if not part:
            break
        body += part
    return body


if __name__ == "__main__":
    auth = socket.socket()
    auth.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    auth.bind(AUTH)
    auth.listen(1)
    auth.settimeout(4)

    proc = subprocess.Popen(
        [GATEWAY, f"{LISTEN[0]}:{LISTEN[1]}", f"{AUTH[0]}:{AUTH[1]}"],
        cwd=REPO, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
    )
    time.sleep(0.5)
    forwarded = None
    try:
        client = socket.create_connection(LISTEN, timeout=3)
        client.settimeout(3)
        # 0205 in 2024 with a January 2024 expiry must be rejected locally.
        client.sendall(frame(request("0100", "0205", "2401")))
        response = read_frame(client)
        mti, code = response[:4].decode(), de39(response)
        assert mti == "0110", f"expected 0110, got {mti}"
        assert code == "54", f"expected DE39 54, got {code!r}"
        print("PASS expired 0100 -> local 0110 DE39=54")

        try:
            peer, _ = auth.accept()
            forwarded = read_frame(peer)
        except socket.timeout:
            forwarded = None
        assert forwarded is None, "expired request was forwarded to the authorizer"
        print("PASS expired request never reached the authorizer")

        # 0220 advice is exempt and must still be forwarded.
        client.sendall(frame(request("0220", "0205", "2401")))
        peer, _ = auth.accept()
        peer.settimeout(2)
        forwarded = read_frame(peer)
        assert forwarded and forwarded[:4] == b"0220", "advice message was not forwarded"
        print("PASS advice message with DE14 is still forwarded")
    finally:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()
        auth.close()
    print("E2E checks complete")
