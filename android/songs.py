#!/usr/bin/env python3
"""Copies songs from this computer to Tape Deck on an Android phone, over USB (USB debugging is on).

    python3 android/songs.py ~/Music                     a folder with all that is in it: songs, and the covers and lyrics beside them
    python3 android/songs.py ~/Music/Erasure ~/Music/ABBA
    python3 android/songs.py --look ~/Music              only says what it would do

It comes into a folder of the same name in the app's. What is there already in the same size is passed over, so it can be stopped and run
again. Files that are only in the cloud (OneDrive, iCloud) are left out: reading them would fetch them onto this computer. --cloud takes them too.
SERIAL=...: which phone, if there are several."""
import os, shlex, subprocess, sys, tarfile, unicodedata

SONGS = {"mp3", "m4a", "mp4", "aac", "flac", "ogg", "opus", "wav", "aif", "aiff", "aifc", "wma"}
BESIDE = {"jpg", "jpeg", "png", "lrc"}
DATALESS = 0x40000000                                   # macOS: the file's contents aren't here
HOME = os.environ.get("ANDROID_HOME", "/opt/homebrew/share/android-commandlinetools")
APP = os.environ.get("APP_ID", "local.tapedeck.android")
DIR = f"/sdcard/Android/data/{APP}/files"
ADB = [os.path.join(HOME, "platform-tools/adb")]


def main():
    look, cloud = "--look" in sys.argv, "--cloud" in sys.argv
    roots = [os.path.abspath(a) for a in sys.argv[1:] if not a.startswith("--")]
    if not roots:
        sys.exit(__doc__)
    on = [l.split()[0] for l in subprocess.run(ADB + ["devices"], capture_output=True, text=True).stdout.splitlines()[1:] if l.endswith("\tdevice")]
    serial = os.environ.get("SERIAL") or (on[0] if len(on) == 1 else None)
    if not serial:
        sys.exit("Not one phone is connected but none or several. Plug it in, turn on USB debugging and allow this computer; or say SERIAL=...")
    ADB.extend(["-s", serial])
    shell = lambda c: subprocess.run(ADB + ["shell", c], capture_output=True, text=True)
    if shell(f"ls -d {DIR}").returncode:
        sys.exit("Tape Deck isn't on that phone, or was never opened there")

    have = {}
    for l in shell(f"cd {DIR} && find . -type f -exec stat -c '%s %n' {{}} +").stdout.splitlines():
        size, _, name = l.partition(" ./")
        if size.isdigit():
            have[name] = int(size)
    todo, there, away, away_bytes, strange = [], 0, 0, 0, 0
    for root in roots:
        up = os.path.dirname(root)
        for d, dirs, files in os.walk(root):
            dirs[:] = sorted(x for x in dirs if not x.startswith("."))
            kind = lambda f: f.rsplit(".", 1)[-1].lower() if "." in f else ""
            if not any(kind(f) in SONGS for f in files):
                continue
            for f in sorted(files):
                if f.startswith(".") or kind(f) not in SONGS | BESIDE:
                    continue
                p = os.path.join(d, f)
                s = os.stat(p)
                to = unicodedata.normalize("NFC", os.path.relpath(p, up))
                if have.get(to) == s.st_size:
                    there += 1
                elif getattr(s, "st_flags", 0) & DATALESS and not cloud:
                    away += 1
                    away_bytes += s.st_size
                elif any(len(x.encode()) > 255 for x in to.split("/")):
                    strange += 1
                elif s.st_size:
                    todo.append((p, to, s.st_size))
    total = sum(t[2] for t in todo)
    print(f"{len(todo)} files to copy, {total / 1e9:.1f} GB; {there} are there already; {away} ({away_bytes / 1e9:.0f} GB) are only in the cloud and stay there" + (f"; {strange} have too long a name" if strange else ""), flush=True)
    free = int(shell(f"df -k {DIR} | tail -1").stdout.split()[3]) * 1024
    if total + 1e9 > free:
        sys.exit(f"The phone has only {free / 1e9:.1f} GB left")
    if look or not todo:
        return
    # one stream of all of it: thousands of files one by one take far longer
    run = subprocess.Popen(ADB + ["exec-in", f"cd {shlex.quote(DIR)} && tar -x -f - && echo done"], stdin=subprocess.PIPE)
    done = said = 0
    with tarfile.open(fileobj=run.stdin, mode="w|", format=tarfile.GNU_FORMAT, bufsize=1 << 20) as t:
        for p, to, size in todo:
            try:
                with open(p, "rb") as f:
                    i = tarfile.TarInfo(to)
                    i.size, i.mode, i.mtime = size, 0o664, int(os.stat(p).st_mtime)
                    t.addfile(i, f)
            except OSError as e:
                sys.exit(f"{p}: {e}")
            done += size
            if done - said > 500e6:
                said = done
                print(f"{done / 1e9:.1f} of {total / 1e9:.1f} GB", flush=True)
    run.stdin.close()
    run.wait()
    n = 0
    now = {}
    for l in shell(f"cd {DIR} && find . -type f -exec stat -c '%s %n' {{}} +").stdout.splitlines():
        size, _, name = l.partition(" ./")
        if size.isdigit():
            now[name] = int(size)
    bad = [to for _, to, size in todo if now.get(to) != size]
    print(f"{len(todo) - len(bad)} of {len(todo)} files are on the phone in full. Tape Deck finds them when it starts anew, or with REBUILD LIBRARY in its settings")
    for b in bad[:10]:
        print("  missing:", b)
    sys.exit(bool(bad))


main()
