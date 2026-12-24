"""Builds a mod's release zip from its build/release.

python E:/Games/xtkit/dev/pack.py           from the mod's folder, after dev/build.ps1 -Preset release

Ultimate ASI Loader ships in the zip under the name the game loads. The PDB is kept beside the zip. What differs between
mods is in the mod's dev/mod.toml:

  name = "That Pacific Drive Mod"
  folder = "PenDriverPro/Binaries/Win64"    where the game's exe is, inside the game's folder. Left out, the zip unpacks
                                            beside the exe
  exe = "PenDriverPro-Win64-Shipping.exe"
  loader = "winmm.dll"                      what the loader is called, winmm.dll when left out
  install = '''...'''                       the install text, with {version} where the version goes

Licences of anything else the mod is built with go in its assets/licenses, and the zip gets every .txt there.

Needs pefile (pip install pefile) for the runtime check.
"""

import argparse
import hashlib
import io
import json
import re
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

from mod import Mod

# The loader build the mods were tested with. Its dinput8.dll is what ships.
LOADER_VERSION = "v10.1.4"
LOADER_ZIP = f"https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/{LOADER_VERSION}/Ultimate-ASI-Loader-NoPDB_x64.zip"
LOADER_ZIP_SHA = "d16e0fccf13b92c07baf41ef5b3394a085a03027f07186a1fc44085c574ca461"
LOADER_DLL_SHA = "badc560e509eb3dc416b9c0aa9d17541ab297fb38d2fdfae52d9699d8c8aed1b"
LOADER_LICENSE = f"https://raw.githubusercontent.com/ThirteenAG/Ultimate-ASI-Loader/{LOADER_VERSION}/license"
LOADER_LATEST = "https://api.github.com/repos/ThirteenAG/Ultimate-ASI-Loader/releases/latest"
LOADER_LICENSE_SHA = "ceca73c504e39084b0b80d2a437aea9988313d1915418d3c629c3e4a8313f5a1"

# What only a dev build has in it: the line the pipe logs, and its name.
DEV_MARKS = (b"XTKIT_DEV_BUILD", "\\\\.\\pipe\\xtkit.".encode("utf-16-le"))

# Players can't be asked to install a runtime, so the ASI must not need one.
RUNTIME = ("vcruntime", "msvcp", "api-ms-win-crt-", "ucrtbase", "concrt", "vccorlib")

def kit(build):
    """The xtkit checkout the release build used, from its CMake cache."""
    cache = build / "CMakeCache.txt"
    if not cache.is_file():
        sys.exit(f"{cache} is missing. Run dev/build.ps1 -Preset release first.")
    match = re.search(r"^XTKIT_DIR:PATH=(.+)$", cache.read_text(encoding="utf-8"), re.MULTILINE)
    if not match or not (Path(match.group(1)) / "LICENSE").is_file():
        sys.exit("The release build's xtkit folder wasn't found.")
    return Path(match.group(1))


def only_release(mod, asi):
    """A release never ships the hot loader, the pipe or the shot program, so a build that has any of them is refused."""
    build = asi.parent
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    if re.search(r"^MOD_HOTLOAD:BOOL=(ON|TRUE|1)$", cache, re.MULTILINE | re.IGNORECASE):
        sys.exit("build/release was configured with MOD_HOTLOAD on. Nothing was packed.")
    for name in (f"{mod.id}Dev.asi", f"{mod.id}Shots.exe"):
        if (build / name).exists():
            sys.exit(f"build/release has {name} in it. Nothing was packed.")
    if dev_parts(asi.read_bytes()):
        sys.exit(f"{asi.name} has xtkit's remote control in it. Nothing was packed.")


def dev_parts(data):
    return any(mark in data for mark in DEV_MARKS)


def runtime_imports(path):
    try:
        import pefile
    except ImportError:
        sys.exit("pefile isn't installed. Run: pip install pefile")
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
    ])
    names = [entry.dll.decode() for attr in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
             for entry in getattr(pe, attr, [])]
    return [name for name in names if name.lower().startswith(RUNTIME)]


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def fetch(cache, url, expected):
    """Downloads once into build/ual and refuses anything that isn't the pinned file."""
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / url.rsplit("/", 1)[1]
    if not path.exists():
        print(f"Downloading {url}")
        with urllib.request.urlopen(url, timeout=60) as response:
            path.write_bytes(response.read())
    data = path.read_bytes()
    if sha256(data) != expected:
        path.unlink()
        sys.exit(f"{path.name} isn't the pinned file. It was deleted, so nothing was packed.")
    return data


def loader(cache):
    with zipfile.ZipFile(io.BytesIO(fetch(cache, LOADER_ZIP, LOADER_ZIP_SHA))) as pack:
        dll = pack.read("dinput8.dll")
    if sha256(dll) != LOADER_DLL_SHA:
        sys.exit("dinput8.dll in the loader zip isn't the tested build.")
    return dll


def newer_loader():
    """Says when a newer loader is out. It's never packed on its own, since players would get a DLL no mod was run with."""
    try:
        with urllib.request.urlopen(LOADER_LATEST, timeout=10) as response:
            latest = json.load(response)["tag_name"]
    except (OSError, ValueError, KeyError):
        print("Couldn't check for a newer ASI loader.")
        return
    if latest != LOADER_VERSION:
        print(f"ASI loader {latest} is out. This packed {LOADER_VERSION}. Try it in a game, then change it in dev/pack.py.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", nargs="?", default=".", help="the mod's folder")
    parser.add_argument("--out", type=Path, help="another folder than dist")
    args = parser.parse_args()
    mod = Mod(args.folder)
    release = mod.release()
    build = mod.root / "build" / "release"
    asi = build / f"{mod.id}.asi"
    if not asi.is_file():
        sys.exit(f"{asi} is missing. Run dev/build.ps1 -Preset release first.")
    xtkit = kit(build)
    only_release(mod, asi)
    bad = runtime_imports(asi)
    if bad:
        sys.exit(f"{asi.name} needs {', '.join(bad)}, which players may not have. Nothing was packed.")

    sources = [mod.root / "CMakeLists.txt", *(mod.root / "src").rglob("*"), xtkit / "CMakeLists.txt",
               *(path for part in ("src", "unreal", "assets") for path in (xtkit / part).rglob("*"))]
    stale = [path for path in sources if path.is_file() and path.stat().st_mtime > asi.stat().st_mtime]
    if stale:
        sys.exit(f"{stale[0]} is newer than the build. Run dev/build.ps1 -Preset release first.")

    folder = release.get("folder", "").strip("/")
    folder = folder and folder + "/"
    winmm = release.get("loader", "winmm.dll")
    for named in (release["exe"], folder.strip("/").replace("/", "\\"), winmm):
        if named not in release["install"]:
            sys.exit(f"The install text in dev/mod.toml doesn't say {named}. Nothing was packed.")
    install = release["install"].replace("{version}", mod.version)
    licenses = f"{folder}plugins/{mod.id}/licenses"
    notices = sorted((build / "vcpkg_installed" / "x64-windows-static" / "share").glob("*/copyright"))
    if not notices:
        sys.exit("The release build has no licences from vcpkg. Run dev/build.ps1 -Preset release first.")

    # Fetched before the zip is opened, so a failed download leaves no half-made zip behind.
    # The loader's files have the same names in every version, so each version has its own folder.
    cache = mod.root / "build" / "ual" / LOADER_VERSION
    loader_dll = loader(cache)
    loader_licence = fetch(cache, LOADER_LICENSE, LOADER_LICENSE_SHA)
    out = args.out / mod.zip.name if args.out else mod.zip
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr(folder + winmm, loader_dll)
        archive.write(asi, f"{folder}plugins/{asi.name}")
        archive.writestr(f"{release['name']} - Install.txt", install.replace("\n", "\r\n"))
        archive.write(mod.root / "LICENSE", f"{licenses}/{mod.id}.txt")
        archive.write(xtkit / "LICENSE", f"{licenses}/xtkit.txt")
        for own in sorted((mod.root / "assets" / "licenses").glob("*.txt")):
            archive.write(own, f"{licenses}/{own.name}")
        archive.writestr(f"{licenses}/UltimateASILoader.txt", loader_licence)
        for font_licence in sorted((xtkit / "assets" / "fonts").glob("OFL-*.txt")):
            archive.write(font_licence, f"{licenses}/{font_licence.name}")
        # Every package vcpkg built is linked in, including what FreeType pulled with it.
        for notice in notices:
            archive.write(notice, f"{licenses}/{notice.parent.name}.txt")
    shutil.copy2(asi.with_suffix(".pdb"), out.with_suffix(".pdb"))

    print(f"{out} ({out.stat().st_size} bytes)")
    with zipfile.ZipFile(out) as archive:
        for name in archive.namelist():
            print(f"  {name}")
    newer_loader()


if __name__ == "__main__":
    main()
