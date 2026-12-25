"""What the release scripts know about a mod: its folder, its id and version from CMakeLists.txt, and dev/mod.toml."""

import re
import subprocess
import sys
import tomllib
from pathlib import Path

KIT = Path(__file__).resolve().parent.parent


class Mod:
    def __init__(self, folder="."):
        self.root = Path(folder).resolve()
        cmake = self.root / "CMakeLists.txt"
        text = cmake.read_text(encoding="utf-8") if cmake.is_file() else ""
        found = re.search(r"project\((That\w+Mod) VERSION (\d+\.\d+\.\d+)", text)
        if not found:
            sys.exit(f"{self.root} isn't a mod's folder. Its CMakeLists.txt has no project(That...Mod VERSION x.y.z).")
        self.id, self.version = found.groups()

    @property
    def zip(self):
        return self.root / "dist" / f"{self.id}-{self.version}.zip"

    def release(self):
        """dev/mod.toml, which says what goes in the zip."""
        path = self.root / "dev" / "mod.toml"
        if not path.is_file():
            sys.exit(f"{path} is missing. dev/pack.py in xtkit says what goes in it.")
        values = tomllib.loads(path.read_text(encoding="utf-8"))
        for key in ("name", "exe", "install"):
            if not isinstance(values.get(key), str) or not values[key]:
                sys.exit(f"dev/mod.toml has no {key}.")
        return values


def build(mod, preset, target="", log=None):
    command = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", KIT / "dev" / "build-mod.ps1",
               "-Root", mod.root, "-Preset", preset]
    if target:
        command += ["-Target", target]
    if subprocess.run(command, stdout=log, stderr=log).returncode:
        sys.exit("The build failed.")
