"""Moves every mod to this copy of xtkit and shows what that changed.

python dev/update.py                    builds every mod in dev/mods.toml and draws all its pages in both layouts
python dev/update.py metro alters       only the mods with that in their id
python dev/update.py --accept           what the last run showed is fine, so the next one compares with it. Builds nothing
python dev/update.py --install          also puts each mod in its game
python dev/update.py --pack             also makes each release zip

Every run ends with a table. The changelog's "Mod changes" that are new for a mod are listed under it, and the pages that
look different are side by side in build/update/changes.html. Both stay until --accept.

--install follows how the game is set up. With the hot loader in its plugins folder it gets the dev build in the loader's
dev folder. Otherwise it gets the release build, once the game is closed. The file it replaces is kept in build/update.
--pack leaves a version that already has a zip alone, so raise the version in CMakeLists.txt first.

dev/mods.toml isn't in git, since it's about one PC:

  [[mod]]
  path = "E:/Games/Metro Exodus/ThatMetroExodusMod"
  exe = "F:/SteamLibrary/steamapps/common/Metro Exodus Enhanced Edition/MetroExodus.exe"    only for --install
"""

import argparse
import html
import json
import re
import shutil
import subprocess
import sys
import tomllib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from mod import KIT, Mod, build
from pack import only_release

LIST = KIT / "dev" / "mods.toml"
OUT = KIT / "build" / "update"
# Each build already uses every core, so more than this only costs memory.
AT_ONCE = 3
WARNING = re.compile(r"\bwarning (?:C|LNK|D|MSB)\d+|CMake (?:Deprecation )?Warning|\[imgui-error\]")


def mods(names):
    if not LIST.is_file():
        sys.exit(f"{LIST} is missing. --help says what goes in it.")
    found = []
    for entry in tomllib.loads(LIST.read_text(encoding="utf-8")).get("mod", []):
        mod = Mod(entry["path"])
        mod.exe = Path(entry["exe"]) if "exe" in entry else None
        found.append(mod)
    for name in names:
        if not any(name.lower() in mod.id.lower() for mod in found):
            sys.exit(f"No mod in {LIST} has '{name}' in its id.")
    return [mod for mod in found if not names or any(name.lower() in mod.id.lower() for name in names)]


def mod_changes():
    """Every bullet under a "Mod changes" heading of the changelog, newest first, each on one line."""
    bullets, inside = [], False
    for line in (KIT / "CHANGELOG.md").read_text(encoding="utf-8").splitlines():
        if line.startswith("#"):
            inside = line.strip() == "### Mod changes"
        elif inside and line.startswith("- "):
            bullets.append(line[2:].strip())
        elif inside and line.strip() and bullets:
            bullets[-1] += " " + line.strip()
    return bullets


def draw(mod, folder, log):
    """All the mod's pages, into a folder that only holds this run's."""
    target = f"{mod.id}Shots"
    build(mod, "dev", target, log)
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    plan = folder.parent / "plan.json"
    plan.write_text(json.dumps({"width": 1920, "height": 1080, "every": True}), encoding="utf-8")
    log.flush()
    if subprocess.run([mod.root / "build" / "dev" / f"{target}.exe", plan, folder], stdout=log, stderr=log).returncode:
        sys.exit("The pages couldn't be drawn.")


def changed(before, after):
    """The names of the pictures that aren't the same in both folders."""
    names = {path.name for folder in (before, after) for path in folder.glob("*.png")}
    return sorted(name for name in names
                  if not (before / name).is_file() or not (after / name).is_file()
                  or (before / name).read_bytes() != (after / name).read_bytes())


def is_running(exe):
    listed = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {exe.name}", "/FO", "CSV", "/NH"], capture_output=True, text=True)
    return listed.returncode != 0 or f'"{exe.name.lower()}"' in listed.stdout.lower()


def install(mod, log):
    if not mod.exe:
        return "no exe in mods.toml"
    if not mod.exe.is_file():
        return "game not installed"
    plugins = mod.exe.parent / "plugins"
    if (plugins / f"{mod.id}Dev.asi").is_file():
        kind, to = "dev", plugins / mod.id / "dev" / f"{mod.id}.asi"
    elif is_running(mod.exe):
        return "game is running, skipped"
    else:
        kind, to = "release", plugins / f"{mod.id}.asi"
        build(mod, "release", log=log)
    asi = mod.root / "build" / kind / f"{mod.id}.asi"
    if kind == "release":
        only_release(mod, asi)
    if to.is_file():
        shutil.copy2(to, OUT / mod.id / "replaced.asi")
    to.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(asi, to)
    return f"{kind} build installed"


def pack(mod, log):
    if mod.zip.exists():
        return f"{mod.version} already has a zip"
    build(mod, "release", log=log)
    log.flush()
    if subprocess.run([sys.executable, KIT / "dev" / "pack.py", mod.root], stdout=log, stderr=log).returncode:
        sys.exit("The zip couldn't be made.")
    return mod.zip.name


def page(rows):
    """changes.html, with each changed page before and after."""
    parts = ["<!doctype html><meta charset=utf-8><title>xtkit changes</title><style>body{background:#3a4450;color:#eee;"
             "font:15px sans-serif}div{display:flex;gap:12px;align-items:start}img{max-width:48vw}</style>"]
    for mod, names in rows:
        parts.append(f"<h2>{html.escape(mod.id)}, {len(names)} changed</h2>")
        for name in names:
            parts.append(f"<h4>{html.escape(name)}</h4><div>")
            for side in ("before", "after"):
                if (OUT / mod.id / side / name).is_file():
                    parts.append(f'<img loading=lazy src="{html.escape(f"{mod.id}/{side}/{name}")}" alt={side}>')
                else:
                    parts.append(f"<p>not there {side}</p>")
            parts.append("</div>")
    path = OUT / "changes.html"
    path.write_text("\n".join(parts), encoding="utf-8")
    return path


def accept(chosen):
    for mod in chosen:
        folder = OUT / mod.id
        if not (folder / "shown.json").is_file():
            print(f"{mod.id}: no finished run to accept")
            continue
        shutil.rmtree(folder / "before", ignore_errors=True)
        shutil.copytree(folder / "after", folder / "before")
        shutil.copy2(folder / "shown.json", folder / "known.json")
        print(f"{mod.id}: accepted")


def update(mod, args, changes):
    """One mod from build to zip. Runs next to the other mods, so it prints nothing."""
    folder = OUT / mod.id
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "shown.json").unlink(missing_ok=True)
    path = folder / "log.txt"
    done = {"result": [], "news": [], "changed": [], "failed": False}
    result = done["result"]
    with path.open("w", encoding="utf-8", errors="replace") as log:
        try:
            build(mod, "dev", log=log)
            draw(mod, folder / "after", log)
            if (folder / "before").is_dir():
                done["changed"] = changed(folder / "before", folder / "after")
                result.append(f"{len(done['changed'])} pages changed")
            else:
                result.append("nothing accepted yet to compare with")
            known = folder / "known.json"
            read = json.loads(known.read_text(encoding="utf-8")) if known.is_file() else []
            done["news"] = [change for change in changes if change not in read]
            (folder / "shown.json").write_text(json.dumps(changes), encoding="utf-8")
            if args.install:
                result.append(install(mod, log))
            if args.pack:
                result.append(pack(mod, log))
        except (SystemExit, OSError) as error:
            done["failed"] = True
            result.append(f"FAILED, {error} See {path}")
    warnings = len(WARNING.findall(path.read_text(encoding="utf-8", errors="replace")))
    if warnings:
        done["failed"] = True
        result.append(f"{warnings} warnings in {path}")
    return done


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*")
    parser.add_argument("--accept", action="store_true")
    parser.add_argument("--install", action="store_true")
    parser.add_argument("--pack", action="store_true")
    args = parser.parse_args()
    if args.accept and (args.install or args.pack):
        parser.error("--accept goes on its own")
    chosen = mods(args.names)
    if args.accept:
        return accept(chosen)

    changes, table, pictures, news, failed = mod_changes(), [], [], [], False
    print(f"Building {', '.join(mod.id for mod in chosen)}...", flush=True)
    with ThreadPoolExecutor(AT_ONCE) as pool:
        for mod, done in zip(chosen, pool.map(lambda mod: update(mod, args, changes), chosen)):
            table.append((mod.id, mod.version, ", ".join(done["result"])))
            news.append((mod, done["news"]))
            if done["changed"]:
                pictures.append((mod, done["changed"]))
            failed |= done["failed"]

    # Mods that are as far behind as each other share a list.
    for change in changes:
        behind = [mod.id for mod, unread in news if change in unread]
        if behind:
            print(f"\nNew for {', '.join(behind)}:\n  {change}")
    print()
    for name, version, result in table:
        print(f"{name:28} {version:8} {result}")
    if pictures:
        print(f"\nBefore and after: {page(pictures)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
