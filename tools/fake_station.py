#!/usr/bin/env python3
"""A fake DCC-EX command station for testing throttles without a layout.

Speaks enough of the DCC-EX native protocol over TCP to exercise a throttle:
status, track power, loco queries, throttle and function commands, a decoder
on the programming track (CV and address reads and writes), programming on
the main, emergency stop and forget. Like JMRI's DCC++ over TCP server, it broadcasts loco and
power changes to every connected client.

    fake_station.py [--port 2560] [--log commands.txt]

With --port 0 it picks a free port and prints "PORT <n>" on its first line.
--log appends every command it receives, one per line.
"""

import argparse
import selectors
import socket
import sys


class Station:
    def __init__(self, log_path):
        self.locos = {}  # cab -> {"speed": 0..126, "forward": bool, "estop": bool, "functions": int}
        self.power = False
        # The decoder on the programming track: short address 3.
        self.prog_cvs = {1: 3, 17: 192, 18: 0, 29: 6}
        self.clients = {}  # socket -> receive buffer
        self.log = open(log_path, "a", buffering=1) if log_path else None

    # --- protocol -----------------------------------------------------------------

    @staticmethod
    def loco_message(cab, loco):
        if loco["estop"]:
            code = 1
        elif loco["speed"] == 0:
            code = 0
        else:
            code = loco["speed"] + 1
        byte = (0x80 if loco["forward"] else 0) | code
        return f"<l {cab} 0 {byte} {loco['functions']}>"

    def loco(self, cab):
        return self.locos.setdefault(cab, {"speed": 0, "forward": True, "estop": False, "functions": 0})

    def handle(self, client, command):
        if self.log:
            self.log.write(f"<{command}>\n")
        op, args = command[:1], command[1:].split()

        def reply(text):
            self.send(client, text)

        def ints():
            return [int(a) for a in args]

        try:
            if op == "s" and not args:
                reply("<iDCC-EX V-5.6.6 / FAKE / NONE G-0000000>")
                reply("<p1>" if self.power else "<p0>")
            elif op in "10" and op and not args:
                self.power = op == "1"
                self.broadcast(f"<p{op}>")
            elif op == "t" and len(args) == 1:
                cab = ints()[0]
                if cab in self.locos:
                    reply(self.loco_message(cab, self.locos[cab]))
                else:
                    reply(f"<l {cab} -1 128 0>")
            elif op == "t" and len(args) in (3, 4):
                values = ints()[-3:]
                cab, speed, direction = values
                loco = self.loco(cab)
                loco["estop"] = speed < 0
                loco["speed"] = max(speed, 0)
                loco["forward"] = direction == 1
                self.broadcast(self.loco_message(cab, loco))
            elif op == "F" and len(args) == 3:
                cab, fn, state = ints()
                loco = self.loco(cab)
                if state:
                    loco["functions"] |= 1 << fn
                else:
                    loco["functions"] &= ~(1 << fn)
                self.broadcast(self.loco_message(cab, loco))
            elif op == "R" and len(args) == 1:
                cv = ints()[0]
                reply(f"<v {cv} {self.prog_cvs.get(cv, 0)}>")
            elif op == "R" and not args:
                cvs = self.prog_cvs
                long_address = cvs[29] & 0x20
                address = ((cvs[17] - 192) << 8 | cvs[18]) if long_address else cvs[1]
                reply(f"<r {address}>")
            elif op == "W" and len(args) == 2:
                cv, value = ints()
                self.prog_cvs[cv] = value
                reply(f"<r {cv} {value}>")
            elif op == "W" and len(args) == 1:
                address = ints()[0]
                if address < 128:
                    self.prog_cvs[1] = address
                    self.prog_cvs[29] &= ~0x20
                else:
                    self.prog_cvs[17] = 192 + (address >> 8)
                    self.prog_cvs[18] = address & 0xFF
                    self.prog_cvs[29] |= 0x20
                reply(f"<w {address}>")
            elif op == "w" and len(args) == 3:
                pass  # programming on the main has no reply
            elif op == "!" and not args:
                for cab, loco in self.locos.items():
                    loco["estop"] = True
                    loco["speed"] = 0
                    self.broadcast(self.loco_message(cab, loco))
            elif op == "-" and len(args) == 1:
                cab = ints()[0]
                if cab == 0:
                    self.locos.clear()
                elif cab in self.locos:
                    del self.locos[cab]
                    self.broadcast(f"<l {cab} 0 1 0>")
                    self.broadcast(f"<- {cab}>")
            else:
                reply("<X>")
        except ValueError:
            reply("<X>")

    # --- networking ---------------------------------------------------------------

    def send(self, client, text):
        try:
            client.sendall((text + "\n").encode())
        except OSError:
            pass

    def broadcast(self, text):
        for client in list(self.clients):
            self.send(client, text)

    def serve(self, port):
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(("127.0.0.1", port))
        server.listen()
        print(f"PORT {server.getsockname()[1]}", flush=True)

        sel = selectors.DefaultSelector()
        sel.register(server, selectors.EVENT_READ)
        while True:
            for key, _ in sel.select():
                if key.fileobj is server:
                    client, _ = server.accept()
                    self.clients[client] = b""
                    sel.register(client, selectors.EVENT_READ)
                    continue
                client = key.fileobj
                data = client.recv(4096)
                if not data:
                    sel.unregister(client)
                    del self.clients[client]
                    client.close()
                    continue
                buf = self.clients[client] + data
                while b">" in buf:
                    start = buf.find(b"<")
                    end = buf.find(b">")
                    if start < 0 or start > end:
                        buf = buf[end + 1:]
                        continue
                    self.handle(client, buf[start + 1:end].decode(errors="replace").strip())
                    buf = buf[end + 1:]
                self.clients[client] = buf


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=2560)
    parser.add_argument("--log", help="append every received command to this file")
    args = parser.parse_args()
    try:
        Station(args.log).serve(args.port)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
