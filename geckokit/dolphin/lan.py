"""A hub for the tapserver Broadband Adapters of several Dolphins on one computer, like GameCubes on one switch. Each
frame starts with its size in two little endian bytes (TAPServerConnection.cpp). Dolphin's IPC adapter does the same,
but not on macOS.

Run: python -m geckokit.dolphin.lan <socket path | host:port> [dhcp]
     (in Dolphin: SerialPort1 = 11, BBA_TAPSERVER_DESTINATION the same)
     dhcp: the hub also hands out addresses, like a router
"""
import os
import selectors
import socket
import struct
import sys

DHCP_HOST = bytes([192, 168, 77, 1])
DHCP_MAC = bytes([2, 0, 0, 0, 0, 1])
DHCP_MAGIC = bytes([99, 130, 83, 99])
DHCP_REPLIES = {1: 2, 3: 5}             # an offer for a discover, an ack for a request


def listen(destination):
    if not destination.startswith("/"):
        host, port = destination.rsplit(":", 1)
        return socket.create_server((host, int(port)))
    if os.path.exists(destination):
        os.unlink(destination)
    server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    server.bind(destination)
    server.listen()
    return server


def checksum(data):
    total = sum(struct.unpack(f">{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


def dhcp_reply(frame, leases):
    """The answer to a DHCP discover or request in an Ethernet frame, or None. Every MAC gets its own address."""
    if len(frame) < 14 + 20 + 8 + 240 or frame[12:14] != b"\x08\x00" or frame[23] != 17:
        return None
    udp = 14 + (frame[14] & 15) * 4
    bootp = udp + 8
    if frame[udp + 2:udp + 4] != b"\x00\x43" or frame[bootp] != 1 or frame[bootp + 236:bootp + 240] != DHCP_MAGIC:
        return None
    kind, at = None, bootp + 240
    while at + 1 < len(frame) and frame[at] != 255:
        if frame[at] == 0:
            at += 1
            continue
        if frame[at] == 53:
            kind = frame[at + 2]
        at += 2 + frame[at + 1]
    if kind not in DHCP_REPLIES:
        return None
    mac = frame[bootp + 28:bootp + 34]
    address = DHCP_HOST[:3] + bytes([leases.setdefault(mac, 10 + len(leases))])
    # Message type, server, one day lease and netmask
    options = (bytes([53, 1, DHCP_REPLIES[kind], 54, 4]) + DHCP_HOST + bytes([51, 4, 0, 1, 81, 128])
               + bytes([1, 4, 255, 255, 255, 0, 255]))
    reply = (bytes([2, 1, 6, 0]) + frame[bootp + 4:bootp + 8] + bytes(8) + address + DHCP_HOST + bytes(4)
             + frame[bootp + 28:bootp + 44] + bytes(192) + DHCP_MAGIC + options).ljust(300, b"\0")
    datagram = struct.pack(">HHHH", 67, 68, 8 + len(reply), 0) + reply
    header = struct.pack(">BBHHHBBH", 0x45, 0, 20 + len(datagram), 0, 0, 64, 17, 0) + DHCP_HOST + bytes([255] * 4)
    header = header[:10] + struct.pack(">H", checksum(header)) + header[12:]
    return bytes([255] * 6) + DHCP_MAC + b"\x08\x00" + header + datagram


def hub(destination, dhcp=False):
    server = listen(destination)
    selector = selectors.DefaultSelector()
    selector.register(server, selectors.EVENT_READ)
    pending = {}                            # per Dolphin, an incomplete frame
    leases = {}                             # per MAC, the last byte of its address
    while True:
        for key, _ in selector.select():
            if key.fileobj is server:
                dolphin, _ = server.accept()
                if dolphin.family in (socket.AF_INET, socket.AF_INET6):
                    dolphin.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                pending[dolphin] = b""
                selector.register(dolphin, selectors.EVENT_READ)
                continue
            dolphin = key.fileobj
            data = dolphin.recv(65536)
            if not data:
                selector.unregister(dolphin)
                del pending[dolphin]
                dolphin.close()
                continue
            data = pending[dolphin] + data
            while len(data) >= 2 and len(data) >= 2 + int.from_bytes(data[:2], "little"):
                size = 2 + int.from_bytes(data[:2], "little")
                for other in pending:
                    if other is not dolphin:
                        other.sendall(data[:size])
                reply = dhcp_reply(data[2:size], leases) if dhcp else None
                if reply:
                    dolphin.sendall(len(reply).to_bytes(2, "little") + reply)
                data = data[size:]
            pending[dolphin] = data


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["dhcp"]):
        sys.exit(__doc__)
    hub(sys.argv[1], len(sys.argv) == 3)
