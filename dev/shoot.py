"""Draws a mod's own pages to transparent pictures, with no game and no window.

python E:/Games/xtkit/dev/shoot.py                       from the mod's folder, dev/nexus/shots/plan.json to dist/shots
python E:/Games/xtkit/dev/shoot.py PLAN --out DIR

The mod's dev build needs xtkit_shots(<target>) after xtkit_hotload in its CMakeLists.txt. A plan is a JSON file:

  {
    "width": 3840, "height": 2160,           the screen, which sets how big the menu is
    "settings": "settings.toml",             what the rows are set to, the defaults when left out
    "data": "entries.json",                  what the lists hold, empty when left out
    "shots": [
      { "file": "keyboard-squad", "layout": "keyboard", "page": "Squad" },
      { "file": "pad-items", "layout": "controller", "page": "Items", "tab": "Spawn", "select": "Medkit" }
    ]
  }

With "every": true in place of the shots it's every page in both layouts, with made-up entries in the lists. That's what
dev/update.py compares. The files it names are looked up beside it. A controller shot with no page is the page list, and
its `prompts` are xbox, playstation or keyboard. `select` picks an entry in the tab's list. The lists come from the running game with
python dev/remote.py save entries.json, or by hand, where an entry only needs a key and a name:

  { "items.spawn": [ { "key": 1, "name": "Medkit", "detail": "Heals", "category": 0, "values": [5, 0, 0, 0] } ] }
"""

import argparse
import subprocess
import sys
from pathlib import Path

from mod import Mod, build


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("plan", nargs="?", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--mod", default=".", type=Path, help="the mod's folder")
    parser.add_argument("--preset", default="dev")
    args = parser.parse_args()
    mod = Mod(args.mod)
    plan = args.plan or mod.root / "dev" / "nexus" / "shots" / "plan.json"
    if not plan.is_file():
        sys.exit(f"{plan} isn't there. --help says what a plan looks like.")
    target = f"{mod.id}Shots"
    build(mod, args.preset, target)
    return subprocess.run([mod.root / "build" / args.preset / f"{target}.exe", plan.resolve(),
                           (args.out or mod.root / "dist" / "shots").resolve()]).returncode


if __name__ == "__main__":
    sys.exit(main())
