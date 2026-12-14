"""Pi side of the board link: send pixel colours to the ESP32, receive touches and encoder turns.

    from board_link import Board
    b = Board("/dev/ttyACM0")          # USB cable to the ESP32 (recommended), or
    b = Board("192.168.1.50")          # Wi-Fi: the IP the ESP32 prints on boot
    b.pixel("W6", (255, 90, 0))        # tag from board_pixels.csv
    b.show()
    for ev in b.events():              # ("T", 13), ("E", +1), ("K", None)
        ...

Pixel tags match the CSV and cut file: HUB1, W1..W22, G1..G15, E1..E27, S1..S9, R1..R21.
"""
import re
import socket

PORT = 4210


class Board:
    def __init__(self, esp_ip, port=PORT):
        self.buf = []
        self.ser = None
        if esp_ip.startswith("/dev/") or esp_ip.upper().startswith("COM"):
            import serial  # pip install pyserial
            self.ser = serial.Serial(esp_ip, 115200, timeout=0)
            self.rx = b""
            return
        self.addr = (esp_ip, port)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setblocking(False)

    def _send(self, line):
        self.buf.append(line)
        if sum(len(x) + 1 for x in self.buf) > 400:  # keep each packet small
            self.flush()

    def flush(self):
        if self.buf:
            data = ("\n".join(self.buf) + "\n").encode()
            if self.ser:
                self.ser.write(data)
            else:
                self.sock.sendto(data, self.addr)
            self.buf = []

    def pixel(self, tag, rgb):
        m = re.fullmatch(r"(HUB|[WGESR])(\d+)", tag)
        if not m:
            raise ValueError(f"bad tag {tag}")
        strip = "H" if m.group(1) == "HUB" else m.group(1)
        r, g, b = (int(max(0, min(255, v))) for v in rgb)
        self._send(f"P {strip} {m.group(2)} {r} {g} {b}")

    def show(self):
        self._send("S")
        self.flush()

    def clear(self):
        self._send("C")

    def brightness(self, v):
        self._send(f"B {int(v)}")

    def events(self):
        """Non-blocking: yield everything the ESP32 has sent since the last call."""
        while True:
            if self.ser:
                self.rx += self.ser.read(1024)
                if b"\n" not in self.rx:
                    return
                *done, self.rx = self.rx.split(b"\n")
                lines = [l.decode(errors="ignore") for l in done]
            else:
                try:
                    data, _ = self.sock.recvfrom(256)
                except BlockingIOError:
                    return
                lines = data.decode(errors="ignore").splitlines()
            for line in lines:
                parts = line.split()
                if not parts:
                    continue
                if parts[0] == "T":
                    yield ("T", int(parts[1]))
                elif parts[0] == "E":
                    yield ("E", int(parts[1]))
                elif parts[0] == "K":
                    yield ("K", None)


if __name__ == "__main__":
    import sys, time
    b = Board(sys.argv[1])
    b.clear()
    for tag in ["HUB1", "W1", "W6", "G5", "E19", "S4", "R10"]:
        b.pixel(tag, (255, 120, 0))
    b.show()
    print("lit a few test pixels; touch a pad or turn the knob (Ctrl-C to stop)")
    while True:
        for ev in b.events():
            print(ev)
        time.sleep(0.02)