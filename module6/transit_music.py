#!/usr/bin/env python3
"""New Haven, Played: the brain. Runs on the Pi with no screen.

Replays the weekday bus + train schedule, drives the LEDs through the ESP32 (USB serial),
reads the 19 touch pads and the knob, and plays the music through SuperCollider (sounds.scd).
Same musical rules as the browser sim.

    python3 transit_music.py                  # finds the ESP32 by itself
    python3 transit_music.py --port none      # no ESP32 (sound only)
    python3 transit_music.py --speed 6 --start 16:30

Pads:  touch = the show pauses and you hear that pad's note; touch it again (or wait 5 s) = show resumes.
Knob:  turn = change the selected pad's note (you hear each one); press = mute the selected pad
       (press again = done), or pause/resume the show if nothing is selected.
"""
import argparse, colorsys, glob, json, math, os, random, re, socket, struct, sys, termios, threading, time, tty

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument("--port", default=None, help="ESP32 serial port, or 'none'")
ap.add_argument("--speed", type=float, default=3.0, help="schedule minutes per real second (3 = a day in 8 min)")
ap.add_argument("--start", default="7:30", help="schedule time to start at, HH:MM")
ap.add_argument("--no-wait", action="store_true", help="don't wait for SuperCollider to be ready")
ARGS = ap.parse_args()

BAUD = 230400               # must match Serial.begin in board.ino
SC_ADDR = ("127.0.0.1", 57110)
LAT = 0.08                  # seconds of look-ahead for timed notes
IDLE_BUS, IDLE_PAD, IDLE_RAIL = 0.05, 0.10, 0.03   # idle LED glow
FPS = 30

# ---------------------------------------------------------------- data
D = json.load(open(os.path.join(HERE, "data.json")))
L = D["leds"]
TRIPS = []
for a in D["trips"]:
    ev = [(a[i], a[i + 1]) for i in range(1, len(a), 2)]
    if all(i == 0 or ev[i][0] >= ev[i - 1][0] for i in range(len(ev))):
        TRIPS.append((a[0], ev, ev[0][0], ev[-1][0]))
TRAINS = D["trains"]
RAIL = D["railLeds"]
SU = next(r["s"] for r in RAIL if r.get("station") == "Union Station")
SS = next(r["s"] for r in RAIL if r.get("station") == "State St")
TV, TLEN = 45, 70
PAD_K = [next(k for k, l in enumerate(L) if l["tag"] == t) for t in D["padTags"]]

# ---------------------------------------------------------------- music rules (same as the sim)
SCALE = [0, 2, 4, 7, 9]                 # major pentatonic
CHORD = [0, 4, 7]
KEYS, KN = [0, 7, 2, 9, 5], ["C", "G", "D", "A", "F"]
# Each route gets its own register and rhythm so the four lines are easy to tell apart.
#        Whalley  Grand  East Chapel  Shelton
OCT  = [0,       -12,   12,          0]        # middle / low / high / middle
GRID = [0.5,     0.25,  1 / 6,       0.375]    # quarter notes / eighths / triplets / dotted eighths
MAXI = 9
INST = [{"soft": "square"}.get(r["inst"], r["inst"]) for r in D["routes"]]   # SynthDef names
HAT = [(6500, .045, .06), (4200, .09, .045), (9000, .035, .05), (7500, .05, .05)]


def trn():
    x = KEYS[S["keyI"] % 5]
    return x - 12 if x > 6 else x


def midi_of(ri, idx):
    n = len(SCALE)
    return 60 + OCT[ri] + 12 * (idx // n) + SCALE[idx % n] + trn()


def cur_chord():
    return [(p + trn() + 12) % 12 for p in CHORD]


hz = lambda m: 440 * 2 ** ((m - 69) / 12)

# ---------------------------------------------------------------- OSC to scsynth
sc = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)


def _s(x):
    b = x.encode() + b"\0"
    return b + b"\0" * (-len(b) % 4)


def osc(addr, *args):
    tags, data = ",", b""
    for a in args:
        if isinstance(a, str):
            tags += "s"; data += _s(a)
        elif isinstance(a, int):
            tags += "i"; data += struct.pack(">i", a)
        else:
            tags += "f"; data += struct.pack(">f", float(a))
    return _s(addr) + _s(tags) + data


def send_at(t, *msgs):
    """Send messages to scsynth, to be played at wall-clock time t."""
    secs = t + 2208988800
    b = b"#bundle\0" + struct.pack(">II", int(secs), int((secs % 1) * 2 ** 32))
    for m in msgs:
        b += struct.pack(">i", len(m)) + m
    sc.sendto(b, SC_ADDR)


def note(inst, m, vel, t, pan=0.0):
    send_at(t, osc("/s_new", inst, -1, 0, 100, "freq", hz(m), "amp", vel, "pan", pan))


def pan_of(k):
    """Stereo position from the stop's place on the map: west = left, east = right."""
    return max(-0.8, min(0.8, (L[k]["x"] / D["board"]) * 1.6 - 0.8))


def play_route_note(ri, m, vel, t, k):
    """One note in the route's own style."""
    p = pan_of(k)
    inst = INST[ri]
    vel *= random.uniform(0.85, 1.05)               # a little human variation
    note(inst, m, vel, t, p)
    if ri == 2:                                     # East Chapel: quiet octave sparkle after each bell
        note(inst, m + 12 if m + 12 <= 96 else m, vel * 0.35, t + 0.18, p)   # capped so it never gets shrill
    elif ri == 3:                                   # Shelton: quick double strike on the marimba
        note(inst, m, vel * 0.55, t + 0.09, p)


def pad_set(**kw):
    args = []
    for k, v in kw.items():
        args += [k, v]
    sc.sendto(osc("/n_set", 2000, *args), SC_ADDR)


def set_pad_chord():
    ch = cur_chord()
    pad_set(f0=hz(36 + ch[0]), f1=hz(48 + ch[1]), f2=hz(48 + ch[2]))


def grid(step):
    return math.ceil((time.time() + LAT) / step) * step

# ---------------------------------------------------------------- ESP32 serial
ser_fd, ser_lock = None, threading.Lock()
inbox, in_lock = [], threading.Lock()


def find_port():
    for pat in ("/dev/ttyACM*", "/dev/ttyUSB*", "/dev/cu.usbmodem*", "/dev/cu.usbserial*"):
        h = sorted(glob.glob(pat))
        if h:
            return h[0]


def open_serial(path):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
    tty.setraw(fd)
    at = termios.tcgetattr(fd)
    at[4] = at[5] = getattr(termios, f"B{BAUD}")
    at[2] |= termios.CLOCAL | termios.CREAD
    at[2] &= ~termios.HUPCL
    termios.tcsetattr(fd, termios.TCSANOW, at)
    return fd


PORT_ARG = None
resend_all = threading.Event()


def drop_serial(why):
    """ESP32 went away (cable bumped, reset): close the port; serial_reader reopens it."""
    global ser_fd
    with ser_lock:
        if ser_fd is not None:
            print(f"!! ESP32 connection lost ({why}); reconnecting...")
            try:
                os.close(ser_fd)
            except OSError:
                pass
            ser_fd = None


def serial_reader():
    """Reads touches/knob from the ESP32. Reconnects by itself if the USB link drops."""
    global ser_fd
    buf = b""
    while True:
        if ser_fd is None:
            port = PORT_ARG or find_port()
            if port:
                try:
                    fd = open_serial(port)
                    with ser_lock:
                        ser_fd = fd
                    buf = b""
                    print("ESP32 reconnected on", port)
                    time.sleep(0.5)
                    resend_all.set()          # LED writer: send every pixel again
                except OSError:
                    pass
            if ser_fd is None:
                time.sleep(1); continue
        try:
            c = os.read(ser_fd, 512)
        except (OSError, TypeError):
            drop_serial("read"); continue
        if not c:
            time.sleep(0.01); continue
        buf += c
        *lines, buf = buf.split(b"\n")
        for raw in lines:
            line = raw.decode(errors="ignore").strip()
            if re.fullmatch(r"(T \d+|E [+-]?1|K)", line):
                with in_lock:
                    inbox.append(line)
            elif line:
                print("esp32:", line)


def ser_send(text):
    if ser_fd is None or not text:
        return
    data = text.encode()
    try:
        with ser_lock:
            while data and ser_fd is not None:
                data = data[os.write(ser_fd, data):]
    except OSError:
        drop_serial("write")

# ---------------------------------------------------------------- state
h, m = map(int, ARGS.start.split(":"))
S = dict(simT=h * 60 + m, playing=True, keyI=0, sel=None, lastEdit=0.0, keyFlash=-1e9, stFlash=-1e9)
P = {}
flash = {}
last_tick = {}
pending = []          # (wall time, function) for delayed actions
n = 0
for k, l in enumerate(L):            # starting notes, same seed as the sim
    if l["pad"]:
        P[k] = 0 if l.get("hub") else (None if n % 4 == 3 else (n * 3 + 2) % (MAXI + 1))
        n += 1


def r_of(k):
    return 0 if L[k].get("hub") else L[k]["route"]


def hit(ri, k):
    idx = P.get(k)
    if idx is None:
        flash[k] = time.time(); return
    t = grid(GRID[ri])
    play_route_note(ri, midi_of(ri, idx), 0.9, t, k)
    flash[k] = t


def tick(ri, k):
    t = grid(0.125)
    if last_tick.get(ri) != t:
        last_tick[ri] = t
        f, d, v = HAT[ri]
        send_at(t, osc("/s_new", "hat", -1, 0, 100, "hpf", f, "dur", d, "amp", v))
    flash[k] = t


def train_arrive():
    now = time.time()
    S["stFlash"] = now
    send_at(now + 0.02, osc("/s_new", "riser", -1, 0, 100))

    def change_key():
        S["keyI"] += 1
        S["keyFlash"] = time.time()
        set_pad_chord()
        pad_set(t_bump=1)
        t = time.time() + 0.03
        ch = cur_chord(); root = ch[0]
        note("pluck", 36 + root, 1.0, t)
        note("pluck", 48 + root, 0.8, t)
        for i, pc in enumerate(ch):
            note("bell", 72 + pc, 0.5, t + 0.08 + i * 0.09)
        print(f"   train at Union Station -> key of {KN[S['keyI'] % 5]}")
    pending.append((now + 0.56, change_key))


def events(a, b):
    for ri, ev, t0, t1 in TRIPS:
        if t0 > b or t1 < a:
            continue
        for t, k in ev:
            if a < t <= b:
                (hit if L[k]["pad"] else tick)(ri, k)
    for t in TRAINS:
        if a < t <= b:
            train_arrive()


def preview():
    k = S["sel"]
    if k is None or P.get(k) is None:
        return
    ri = r_of(k)
    t = time.time() + 0.02
    play_route_note(ri, midi_of(ri, P[k]), 0.8, t, k)
    flash[k] = t


EDIT_TIMEOUT = 5.0   # seconds of no touching/turning before the show resumes by itself


def end_edit(why):
    k = S["sel"]
    S["sel"] = None
    if k is not None:
        note_name = "muted" if P.get(k) is None else f"note {P[k]}"
        print(f"   done editing {L[k]['name']} ({note_name}) -> {why}, show resumes")


def select(k):
    """Tap a pad: the show pauses and you hear the pad's note. Tap it again (or wait) to resume."""
    S["lastEdit"] = time.time()
    if S["sel"] == k:
        end_edit("tapped again"); return
    if S["sel"] is None:
        print("   show paused for editing")
    S["sel"] = k
    if P.get(k) is None:
        P[k] = 4
    preview()


def nudge(d):
    k = S["sel"]
    if k is None:
        return
    cur = P.get(k)
    nx = (0 if d > 0 else MAXI) if cur is None else max(0, min(MAXI, cur + d))
    S["lastEdit"] = time.time()
    if nx != cur:
        P[k] = nx
        preview()


def press():
    if S["sel"] is not None and P.get(S["sel"]) is None:
        end_edit("knob pressed")              # already muted: press again = done
    elif S["sel"] is not None:
        P[S["sel"]] = None
        S["lastEdit"] = time.time()
        print(f"   muted {L[S['sel']]['name']}")
    else:
        S["playing"] = not S["playing"]
        print("   playing" if S["playing"] else "   paused")


def handle_input():
    with in_lock:
        msgs = inbox[:]; inbox.clear()
    for line in msgs:
        p = line.split()
        if p[0] == "T":
            i = int(p[1])
            if 0 <= i < len(PAD_K):
                select(PAD_K[i])
                print(f"<< pad {i}: {L[PAD_K[i]]['name']}")
        elif p[0] == "E":
            nudge(1 if int(p[1]) > 0 else -1)
        elif p[0] == "K":
            press()

# ---------------------------------------------------------------- LEDs
def hex_rgb(hx):
    hx = hx.lstrip("#")
    return [int(hx[i:i + 2], 16) for i in (0, 2, 4)]


def hsl(hue, s, l):
    r, g, b = colorsys.hls_to_rgb(hue / 360, l / 100, s / 100)
    return [r * 255, g * 255, b * 255]


def p_rgb(i):
    return hsl(round(i / MAXI * 280), 85, 55)


def sc_(c, v):
    return tuple(int(round(max(0, min(255, x * v)) / 6) * 6) for x in c)


def mix(a, b, f):
    return [x + (y - x) * f for x, y in zip(a, b)]


ROUTE_RGB = [hex_rgb(r["color"]) for r in D["routes"]]
want, want_lock = {}, threading.Lock()


def led_writer():
    """Own thread: sends only pixels that changed, so a slow serial link never delays the music."""
    sent, full = {}, 0
    while True:
        t0 = time.time()
        if t0 - full > 2 or resend_all.is_set():   # resend everything every 2 s, and right after a reconnect
            sent, full = {}, t0
            resend_all.clear()
        with want_lock:
            snap = dict(want)
        lines = []
        for tag, c in snap.items():
            if sent.get(tag) != c:
                sent[tag] = c
                mm = re.fullmatch(r"(HUB|[WGESR])(\d+)", tag)
                strip = "H" if mm.group(1) == "HUB" else mm.group(1)
                lines.append(f"P {strip} {mm.group(2)} {c[0]} {c[1]} {c[2]}")
        if lines:
            ser_send("\n".join(lines) + "\nS\n")
        time.sleep(max(0, 1 / FPS - (time.time() - t0)))


def led_frame(now):
    t = S["simT"]
    gl = [0.0] * len(L)
    buses = 0
    for ri, ev, t0, t1 in TRIPS:
        if t < t0 or t > t1:
            continue
        i = 0
        while i < len(ev) - 1 and ev[i + 1][0] <= t:
            i += 1
        if i >= len(ev) - 1:
            continue
        (ta, ka), (tb, kb) = ev[i], ev[i + 1]
        f = (t - ta) / (tb - ta) if tb > ta else 0
        gl[ka] = max(gl[ka], 1 - f); gl[kb] = max(gl[kb], f)
        buses += 1
    near = 0.0
    for a in TRAINS:
        d = a - t
        if -1 <= d <= 4:
            near = max(near, 1 - d / 4 if d >= 0 else 1 + d)
    rg = [0.0] * len(RAIL); stS = 0.0
    for ti, a in enumerate(TRAINS):
        arm = "east" if ti % 2 else "north"
        head = SU + (t - a) * TV
        end = D["railJ"] + D["railArmLen"][arm]
        if head < -10 or head - TLEN > end:
            continue
        for i, r in enumerate(RAIL):
            pos = r["s"] if r["arm"] == "trunk" else (D["railJ"] + r["s"] if r["arm"] == arm else None)
            if pos is None:
                continue
            d = head - pos
            if -12 <= d <= TLEN:
                rg[i] = max(rg[i], 1 + d / 12 if d < 0 else 1 - 0.5 * d / TLEN)
        ds = abs(head - SS)
        if ds < 25:
            stS = max(stS, 1 - ds / 25)
    uf = max(near * 0.5, max(0, 1 - (now - S["stFlash"]) / 0.9))
    kf = max(0, 1 - (now - S["keyFlash"]) / 2.0)
    blink = (math.sin(now * 1000 / 140) + 1) / 2
    key_rgb = hsl((S["keyI"] % 5) * 72, 80, 55)

    out = {}
    for k, l in enumerate(L):
        fl = max(0, 1 - (now - flash[k]) / (0.5 if l["pad"] else 0.3)) if k in flash and now >= flash[k] else 0
        base = [255, 255, 255] if l.get("hub") else ROUTE_RGB[l["route"]]
        if not l["pad"]:
            v = max(gl[k] * 0.8, fl)
            out[l["tag"]] = sc_(base, IDLE_BUS + (1 - IDLE_BUS) * v * v)
            continue
        idx = P.get(k)
        c = [255, 255, 255] if idx is None else p_rgb(idx)
        v = IDLE_PAD + (1 - IDLE_PAD) * fl
        if idx is None:
            v *= 0.5
        if S["sel"] == k:
            c = mix(c, [255, 255, 255], blink * 0.6); v = max(v, 0.35 + 0.5 * blink)
        out[l["tag"]] = sc_(c, v)
    for i, r in enumerate(RAIL):
        if r.get("station") == "Union Station":
            v = max(0.15, uf)
        elif r.get("station"):
            v = max(0.12, stS)
        else:
            v = IDLE_RAIL + (1 - IDLE_RAIL) * rg[i]
        c = [255, 240, 220]
        if kf > 0:
            c = mix(c, key_rgb, min(1, kf * 1.5))
        out[r["tag"]] = sc_(c, max(v, kf * 0.8))

    with want_lock:
        want.update(out)
    pad_set(amp=(0.05 + 0.06 * near) if (S["playing"] and S["sel"] is None) else 0.0)   # drone fades while editing
    return buses

# ---------------------------------------------------------------- main
def main():
    global PORT_ARG
    if ARGS.port == "none":
        print("no ESP32 (--port none): sound only")
    else:
        PORT_ARG = ARGS.port
        threading.Thread(target=serial_reader, daemon=True).start()   # finds/opens the port, reconnects if lost
        threading.Thread(target=led_writer, daemon=True).start()
        if not (PORT_ARG or find_port()):
            print("no ESP32 found yet: will connect when it is plugged in")
    if not ARGS.no_wait:
        print("waiting for SuperCollider (sounds.scd)...")
        while not os.path.exists("/tmp/sounds_ready"):
            time.sleep(0.25)
    set_pad_chord()
    print(f"playing from {ARGS.start} at {ARGS.speed}x  (key of C)")
    last = time.time(); last_led_t = 0; last_print = 0
    while True:
        now = time.time()
        dt = min(0.1, now - last); last = now
        handle_input()
        if S["playing"] and S["sel"] is None:      # paused while a pad is being edited
            nt = S["simT"] + dt * ARGS.speed
            if nt >= 1440:
                nt -= 1440; S["keyI"] = 0; set_pad_chord()
            else:
                events(S["simT"], nt)
            S["simT"] = nt
        for item in [p for p in pending if p[0] <= now]:
            pending.remove(item); item[1]()
        if S["sel"] is not None and now - S["lastEdit"] > EDIT_TIMEOUT:
            end_edit(f"{EDIT_TIMEOUT:.0f} s idle")
        if now - last_led_t >= 1 / FPS:
            last_led_t = now
            buses = led_frame(now)
            if now - last_print > 10:
                last_print = now
                t = S["simT"]
                print(f"{int(t // 60):02d}:{int(t % 60):02d}  key {KN[S['keyI'] % 5]}  {buses} buses")
        time.sleep(0.004)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pad_set(amp=0.0); ser_send("C\nS\n")