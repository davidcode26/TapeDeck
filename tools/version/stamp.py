#!/usr/bin/env python3
"""
Writes src/app/version_stamp.h before each build: when the commit being built was made (UTC) and its number, such as
"2026-12-22 20:15 f36dfe3", with a + if files were changed since. The deck compares these to see whether the
firmware on GitHub is newer (src/app/update.h). Touches the file only if it changes, so that nothing is rebuilt for it.
"""
import os
import subprocess


def git(root, *args):
    r = subprocess.run(["git", "-C", root, *args], capture_output=True, text=True, env={**os.environ, "TZ": "UTC"})
    return r.stdout.strip() if r.returncode == 0 else ""


def stamp(root):
    try:
        when = git(root, "log", "-1", "--date=format-local:%Y-%m-%d %H:%M", "--format=%cd")
        what = git(root, "rev-parse", "HEAD")[:7]
        changed = git(root, "status", "--porcelain", "--untracked-files=no")
    except OSError:                          # no git here
        when = what = changed = ""
    text = f'#pragma once\n/* written by tools/version/stamp.py */\n#define TD_VERSION "{when} {what}{"+" if changed else ""}"\n' if when and what \
        else '#pragma once\n#define TD_VERSION "unknown"\n'
    path = os.path.join(root, "src", "app", "version_stamp.h")
    try:
        with open(path) as f:
            if f.read() == text:
                return
    except OSError:
        pass
    with open(path, "w") as f:
        f.write(text)


if __name__ == "__main__":
    stamp(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
else:                                        # from PlatformIO
    Import("env")                            # noqa: F821
    stamp(env.subst("$PROJECT_DIR"))         # noqa: F821
