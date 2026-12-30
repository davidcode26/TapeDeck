#!/usr/bin/env python3
"""The other end of board/headless.c: a finger for, and pictures of, a deck without a display (the Function-CoreBoard-1).

    deck.py shot screen.png            a picture of the screen as it is now
    deck.py tap 240 400                a finger there for a moment (tap 240 400 800: held for 800 ms)
    deck.py swipe 240 600 240 200      from there to there (a fifth number: in so many ms)
    deck.py down 100 100 / move 120 100 / up
    deck.py key play                   rec play stop pause split rew ff vol+ vol- mode toggle; "key stop long"
    deck.py size
    deck.py wifi "My Network" "its password"      joins a Wi-Fi network, which the deck keeps;  deck.py forget "My Network"
    deck.py ip                         where the deck is on the network: its screen is a web page there
    deck.py log [seconds]              what the deck's console says, for so long (forever without a number)
Several at once, with "," between them:   deck.py tap 240 400 , shot after.png
A number alone waits so many seconds:     deck.py tap 240 400 , 0.5 , shot after.png

The port is the board's USB Serial/JTAG socket: --port /dev/cu.usbmodem101, or $DECK_PORT, or the only /dev/cu.usbmodem* there is.
Needs pyserial; PlatformIO has it:  ~/.platformio/penv/bin/python tools/headless/deck.py ...
"""
import base64, glob, os, struct, sys, time, zlib

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing. Run it with PlatformIO's Python: ~/.platformio/penv/bin/python " + sys.argv[0])


def port_name(args):
    if "--port" in args:
        i = args.index("--port")
        name = args[i + 1]
        del args[i:i + 2]
        return name
    if os.environ.get("DECK_PORT"):
        return os.environ["DECK_PORT"]
    found = sorted(glob.glob("/dev/cu.usbmodem*")) or sorted(glob.glob("/dev/ttyACM*"))
    if len(found) != 1:
        sys.exit("Which port? --port NAME or $DECK_PORT. Found: " + (", ".join(found) or "none"))
    return found[0]


def open_port(name):
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = name, 115200, 0.2
    s.dtr, s.rts = True, False                  # as they are when it opens: letting go of DTR first would restart the board
    s.open()
    return s


class Deck:
    def __init__(self, s, quiet=False):
        self.s, self.rest, self.quiet = s, b"", quiet

    def lines(self, seconds):
        """Lines as they come, until so many seconds have passed without the caller stopping."""
        end = None if seconds is None else time.time() + seconds
        while end is None or time.time() < end:
            at = self.rest.find(b"\n")
            if at < 0:
                self.rest += self.s.read(65536)
                continue
            line, self.rest = self.rest[:at], self.rest[at + 1:]
            yield line.decode("utf-8", "replace").rstrip("\r")

    def ask(self, what, seconds=8):
        """Sends a line; returns the deck's answer to it (the text after "TD ")."""
        self.s.write((what + "\n").encode())
        self.s.flush()
        for line in self.lines(seconds):
            if line.startswith("TD ERR"):
                sys.exit(line)
            if line.startswith("TD OK") or line.startswith("TD SIZE") or line.startswith("TD SHOT"):
                return line[3:]
            if not self.quiet and line and not line.startswith("TD:"):
                print(line, file=sys.stderr)
        sys.exit("The deck doesn't answer \"%s\". Is it the headless firmware (env:coreboard1), and is nothing else using the port?" % what)

    def shot(self, path):
        for attempt in range(3):
            w, h = (int(x) for x in self.ask("shot").split()[1:3])
            parts, end = [], None
            for line in self.lines(30):
                if line.startswith("TD:"):
                    parts.append(line[3:])
                elif line.startswith("TD END"):
                    end = line.split()
                    break
                elif not self.quiet and line:
                    print(line, file=sys.stderr)
            try:
                runs = base64.b64decode("".join(parts), validate=True)
            except Exception:
                runs = b""
            if end and len(runs) == int(end[2]) and zlib.crc32(runs) == int(end[3], 16):
                break
            print("the picture came damaged: once more", file=sys.stderr)
        else:
            sys.exit("The picture came damaged three times")
        px = bytearray()
        for i in range(0, len(runs), 3):
            v = runs[i + 1] | runs[i + 2] << 8
            r, g, b = v >> 11, v >> 5 & 63, v & 31
            px += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)) * (runs[i] + 1)
        if len(px) < w * h * 3:
            sys.exit("The picture is too short")
        rows = b"".join(b"\0" + bytes(px[y * w * 3:(y + 1) * w * 3]) for y in range(h))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))
        print("%s: %dx%d" % (path, w, h))


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        sys.exit(__doc__)
    deck = Deck(open_port(port_name(args)), quiet="--quiet" in args)
    args = [a for a in args if a != "--quiet"]
    steps, one = [], []
    for a in args + [","]:
        if a == ",":
            if one:
                steps.append(one)
            one = []
        else:
            one.append(a)
    for st in steps:
        if st[0] == "shot":
            deck.shot(st[1] if len(st) > 1 else "screen.png")
        elif st[0] == "log":
            try:
                for line in deck.lines(float(st[1]) if len(st) > 1 else None):
                    if not line.startswith("TD:"):
                        print(line)
            except KeyboardInterrupt:
                pass
        elif len(st) == 1 and st[0].replace(".", "", 1).isdigit():
            time.sleep(float(st[0]))
        elif st[0] == "wifi" and len(st) == 3:
            print(deck.ask("wifi " + st[1] + "\t" + st[2]))      # a tab between them: the name may have spaces
        elif st[0] == "forget":
            print(deck.ask("forget " + " ".join(st[1:])))
        else:
            print(deck.ask(" ".join(st)))


if __name__ == "__main__":
    main()
