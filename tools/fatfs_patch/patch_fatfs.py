#!/usr/bin/env python3
"""
Generates components/fatfs: ESP-IDF's FAT component with exFAT switched on, so
SDXC cards work as sold. ESP-IDF hard-codes FF_FS_EXFAT to 0 with no Kconfig
option; the rest of its FAT layer already supports exFAT.

The framework package is never modified. ESP-IDF picks a project component over
the framework one of the same name.

Run directly (python3 tools/fatfs_patch/patch_fatfs.py [IDF_PATH]) or from
PlatformIO as an extra script. Re-generates only when the framework or this
script changes.
"""
import hashlib
import os
import shutil
import sys

OLD = "#define FF_FS_EXFAT\t\t0\n"
NEW = "#define FF_FS_EXFAT\t\t1\t/* Tape Deck patch (tools/fatfs_patch): was 0 */\n"
SKIP = shutil.ignore_patterns("test_apps", "host_test", "test_*", "__pycache__")


def fingerprint(src, script):
    h = hashlib.sha256()
    for base, dirs, files in os.walk(src):
        dirs[:] = sorted(d for d in dirs if not d.startswith("test") and d not in ("host_test", "__pycache__"))
        for name in sorted(files):
            with open(os.path.join(base, name), "rb") as f:
                h.update(os.path.relpath(f.name, src).encode() + f.read())
    with open(script, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def generate(idf_path, project_dir, script):
    src = os.path.join(idf_path, "components", "fatfs")
    dst = os.path.join(project_dir, "components", "fatfs")
    stamp = os.path.join(dst, ".tapedeck-patch")
    fp = fingerprint(src, script)
    if os.path.exists(stamp):
        with open(stamp) as f:
            if f.read().strip() == fp:
                return
    conf = os.path.join("src", "ffconf.h")
    with open(os.path.join(src, conf), encoding="utf-8") as f:
        text = f.read()
    if text.count(OLD) != 1:
        raise SystemExit("fatfs patch: FF_FS_EXFAT line not found in " + os.path.join(src, conf))
    if os.path.lexists(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst, ignore=SKIP)
    with open(os.path.join(dst, conf), "w", encoding="utf-8") as f:
        f.write(text.replace(OLD, NEW))
    with open(stamp, "w") as f:
        f.write(fp + "\n")
    print("Tape Deck: generated components/fatfs (exFAT enabled)")


if "Import" in globals():  # PlatformIO extra script
    Import("env")  # noqa: F821
    _proj = env.subst("$PROJECT_DIR")  # noqa: F821
    generate(env.PioPlatform().get_package_dir("framework-espidf"), _proj,  # noqa: F821
             os.path.join(_proj, "tools", "fatfs_patch", "patch_fatfs.py"))
elif __name__ == "__main__":
    _me = os.path.abspath(__file__)
    _proj = os.path.dirname(os.path.dirname(os.path.dirname(_me)))
    _idf = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("IDF_PATH") or os.path.expanduser("~/.platformio/packages/framework-espidf")
    # without a framework, what tools/libs/fetch.py has made is enough for the apps
    if os.path.isdir(os.path.join(_idf, "components", "fatfs")) or not os.path.exists(os.path.join(_proj, "components", "fatfs", ".tapedeck-patch")):
        generate(_idf, _proj, _me)
