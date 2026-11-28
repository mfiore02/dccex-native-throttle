# dccex.py - DCC-EX native protocol test client for MicroPython (Pico W / Pico 2 W / ESP32-C3)
#
# Proves ESP32 -> WiFi -> JMRI "DCC++ over TCP Server" -> DCC-EX, incl. PROG-track CV reads.
# The REPL is the CLI:
#
#   >>> from dccex import *
#   >>> wifi("ssid", "password")
#   >>> d = DCCEX("192.168.1.50", PORT)     # port from JMRI's DCC++ over TCP Server window
#   >>> d.power(True)
#   >>> d.loco(3); d.speed(30); d.fn(0, True)
#   >>> d.rcv(1)                            # read CV1 on PROG -> value, or -1
#   >>> d.pom(3, 10)                        # write CV3=10 on MAIN to current loco
#   >>> d.listen(10)                        # dump all server traffic for 10 s
#   >>> d.raw("<s>")

import network, socket, time

def wifi(ssid, pw, txpower=None):   # ESP32-C3 SuperMini: pass txpower=8.5
    t0 = time.ticks_ms()
    w = network.WLAN(network.STA_IF)
    w.active(True)
    # Many ESP32-C3 SuperMinis have a badly matched antenna and won't associate at
    # full power. Not every port supports txpower (e.g. Pico W / CYW43), so skip if not.
    if txpower is not None:
        try:
            w.config(txpower=txpower)
        except Exception as e:   # ports differ: TypeError on rp2, ValueError elsewhere
            print("txpower not set:", e)
    if not w.isconnected():
        w.connect(ssid, pw)
        while not w.isconnected():
            time.sleep_ms(100)
    print("WiFi up in %d ms, IP %s, RSSI %d dBm"
          % (time.ticks_diff(time.ticks_ms(), t0), w.ifconfig()[0], w.status("rssi")))
    return w


class DCCEX:
    def __init__(self, host, port, show_broadcasts=True):
        self.host, self.port = host, port
        self.show_broadcasts = show_broadcasts   # False hides <l ...> loco broadcasts
        self.cab, self._speed, self.dir = 3, 0, 1
        self._buf = b""
        self.connect()

    # ---------- transport ----------
    def connect(self):
        t0 = time.ticks_ms()
        self.s = socket.socket()
        self.s.connect(socket.getaddrinfo(self.host, self.port)[0][-1])
        self.s.setblocking(False)
        print("TCP connected in %d ms" % time.ticks_diff(time.ticks_ms(), t0))
        self.raw("<s>")

    def _frames(self):
        """Yield complete <...> frames that have arrived so far."""
        try:
            data = self.s.recv(512)
            if data == b"":
                raise OSError("server closed connection")
            if data:
                self._buf += data
        except OSError as e:
            if e.args and e.args[0] == 11:   # EAGAIN: nothing waiting
                pass
            else:
                raise
        while True:
            a = self._buf.find(b"<")
            if a < 0:
                self._buf = b""
                return
            b = self._buf.find(b">", a)
            if b < 0:
                self._buf = self._buf[a:]
                return
            frame = self._buf[a:b + 1].decode()
            self._buf = self._buf[b + 1:]
            yield frame

    def _show(self, f, t0):
        if not self.show_broadcasts and f.startswith("<l"):
            return
        print("<< %s  (+%d ms)" % (f, time.ticks_diff(time.ticks_ms(), t0)))

    def raw(self, cmd, wait_ms=300, until=None):
        """Send cmd, print replies for wait_ms. If `until` is a tuple of prefixes
        like ('<r',), return the first matching frame (or None on timeout)."""
        print(">> " + cmd)
        self.s.send((cmd + "\n").encode())
        t0 = time.ticks_ms()
        while time.ticks_diff(time.ticks_ms(), t0) < wait_ms:
            for f in self._frames():
                self._show(f, t0)
                if until and any(f.startswith(u) for u in until):
                    return f
            time.sleep_ms(10)
        return None

    def listen(self, secs=10):
        t0 = time.ticks_ms()
        while time.ticks_diff(time.ticks_ms(), t0) < secs * 1000:
            for f in self._frames():
                self._show(f, t0)
            time.sleep_ms(10)

    # ---------- driving ----------
    def loco(self, addr):
        self.cab, self._speed = addr, 0

    def _throttle(self):
        self.raw("<t %d %d %d>" % (self.cab, self._speed, self.dir))

    def speed(self, v):
        self._speed = max(0, min(126, v)); self._throttle()

    def fwd(self):  self.dir = 1; self._throttle()
    def rev(self):  self.dir = 0; self._throttle()
    def stop(self): self._speed = 0; self._throttle()
    def estop(self): self._speed = 0; self.raw("<!>")

    def fn(self, n, on):
        self.raw("<F %d %d %d>" % (self.cab, n, 1 if on else 0))

    def power(self, on):
        self.raw("<1>" if on else "<0>")

    def status(self):
        self.raw("<s>", wait_ms=1000)

    # ---------- programming ----------
    @staticmethod
    def _last_int(frame):
        if not frame:
            return None
        if frame.startswith("<X"):
            print("!! command station rejected it (<X>): busy or invalid")
            return None
        return int(frame.strip("<>").split()[-1])

    def rcv(self, cv):
        """Read CV on PROG track. Returns value, -1 on failed read, None on timeout.
        DCC-EX answers <R cv> with a verify reply <v cv value>, not <r ...>."""
        return self._last_int(self.raw("<R %d>" % cv, wait_ms=5000, until=("<v", "<X")))

    def raddr(self):
        """Read loco address on PROG track."""
        return self._last_int(self.raw("<R>", wait_ms=5000, until=("<r", "<X")))

    def wcv(self, cv, val):
        """Write CV on PROG track. Returns written value, or -1 on failure."""
        return self._last_int(self.raw("<W %d %d>" % (cv, val), wait_ms=5000, until=("<r", "<X")))

    def pom(self, cv, val):
        """Write CV on MAIN to the current loco (no readback possible)."""
        self.raw("<w %d %d %d>" % (self.cab, cv, val))
