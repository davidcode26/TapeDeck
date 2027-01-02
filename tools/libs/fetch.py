#!/usr/bin/env python3
"""
Fetches what the Mac app, the iPhone app and the screen tests need of the firmware's libraries: LVGL, the headers of
Espressif's audio codecs, and those of FatFs; and Opus and Vorbis themselves, which on a board are in Espressif's codecs. For a computer that hasn't built the firmware: python3 tools/libs/fetch.py

They are those of dependencies.lock. The first two go where Espressif's component manager keeps its own, FatFs' headers to
components/fatfs, as tools/fatfs_patch makes them. What is there already stays. Prints where LVGL is.
"""
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.expanduser("~/Library/Caches/Espressif/ComponentManager")
API = "https://components.espressif.com/api/components/"
XIPH = "https://downloads.xiph.org/releases/"
# where in the cache, what, its SHA-256, and the files that are needed. mac/headers.sh names the versions too
OPUS = "opus-1.6.1", "opus/opus-1.6.1.tar.gz", "6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1", \
    r"COPYING|\w+_sources\.mk|(include|src|celt|silk)/([\w-]+/)*[\w-]+\.[ch]"                 # without the neural networks: they are most of the download
VORBIS = "vorbis-1.3.7", "vorbis/libvorbis-1.3.7.tar.xz", "b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b", \
    r"COPYING|include/vorbis/codec\.h|lib/(?!vorbis|barkmel|psytune|tone)\w+\.[ch]"             # without the encoder's tables
OGG = "ogg-1.3.5", "ogg/libogg-1.3.5.tar.xz", "c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705", \
    r"COPYING|include/ogg/(ogg|os_types)\.h|src/bitwise\.c"                                     # Vorbis reads its bits with it
IDF = "https://raw.githubusercontent.com/espressif/esp-idf/v{}/components/fatfs/"


def get(url):
    if not url.startswith("https://"):
        sys.exit(f"Not a safe address: {url}")
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()


def locked(name):
    """the version and the hash that the firmware is built with"""
    with open(os.path.join(ROOT, "dependencies.lock"), encoding="utf-8") as f:
        part = re.search(rf"^  {re.escape(name)}:\n((?:    .*\n)+)", f.read(), re.M).group(1)
    digest = re.search(r"^    component_hash: (\S+)", part, re.M)
    return re.search(r"^    version: (\S+)", part, re.M).group(1), digest and digest.group(1)


def fetch(name):
    version, digest = locked(name)
    folder = f"{name.replace('/', '__')}_{version}_{digest[:8]}"
    for d in os.listdir(CACHE) if os.path.isdir(CACHE) else []:
        if os.path.isdir(os.path.join(CACHE, d, folder)):
            return os.path.join(CACHE, d, folder)
    found = [v for v in json.loads(get(API + name))["versions"] if v["version"] == version]
    if not found or found[0]["component_hash"] != digest:
        sys.exit(f"{name} {version} isn't the one in dependencies.lock any more")
    to = os.path.join(CACHE, "tapedeck", folder)
    with zipfile.ZipFile(io.BytesIO(get(found[0]["url"]))) as z:
        z.extractall(to + ".new")                # it leaves out what would lead somewhere else
    os.rename(to + ".new", to)
    return to


def sources(name, path, digest, files):
    """the sources that a decoder or encoder is made of"""
    to = os.path.join(CACHE, "tapedeck", name)
    if os.path.isdir(to):
        return
    data = get(XIPH + path)
    if hashlib.sha256(data).hexdigest() != digest:
        sys.exit(f"{name} isn't what it was")
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        for m in t:
            inside = m.name.partition("/")[2]
            if m.isfile() and re.fullmatch(files, inside):
                path = os.path.join(to + ".new", inside)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "wb") as f:
                    f.write(t.extractfile(m).read())
    os.rename(to + ".new", to)


def fatfs():
    if os.path.exists(os.path.join(ROOT, "components", "fatfs", ".tapedeck-patch")):
        return
    with tempfile.TemporaryDirectory() as t:
        fat = os.path.join(t, "components", "fatfs")
        for name in ("src/ff.h", "src/ffconf.h", "src/diskio.h", "src/ff.c", "vfs/vfs_fat.c", "diskio/diskio_sdmmc.c"):      # what the apps include, and what is patched
            os.makedirs(os.path.dirname(os.path.join(fat, name)), exist_ok=True)
            with open(os.path.join(fat, name), "wb") as f:
                f.write(get(IDF.format(locked("idf")[0]) + name))
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "fatfs_patch", "patch_fatfs.py"), t], check=True, stdout=sys.stderr)


if __name__ == "__main__":
    fatfs()
    fetch("espressif/esp_audio_codec")
    for part in (OPUS, VORBIS, OGG):
        sources(*part)
    print(fetch("lvgl/lvgl"))
