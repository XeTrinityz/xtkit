"""Works every row of a running dev build through the pipe and checks that each one does what it was told.

python dev/drive.py --exe build/tools/offline/Release/xtoffline.exe --serve
python dev/drive.py --exe build/tools/sandbox/Release/xtsandbox.exe --background
python dev/drive.py --mod ThatSandboxMod          one that's already running

It sets every value, presses every button and runs every list, so point it at the sandbox and not at a game you care
about. Every row is put back after. Buttons that open a web page or a folder are left out, unless --windows is given.
The menu is opened and closed in both layouts too, except with --serve, which has no window to open it in.
"""

import argparse
import subprocess
import sys
import time
from pathlib import Path

from remote import Refused, Remote, rows_of

OPENS_A_WINDOW = {"settings.about.github", "settings.about.nexus", "settings.about.logs",
                  "settings.updates.get"}
# Picked by the layout checks. Setting it in the middle of a run would move the menu under the other rows.
LAYOUT = "settings.menu.layout"


class Drive:
    def __init__(self, remote, windows):
        self.remote = remote
        self.windows = windows
        self.passed = 0
        self.failed = []
        self.skipped = []

    def expect(self, what, good, got=""):
        if good:
            self.passed += 1
        else:
            self.failed.append(f"{what}{f', got {got}' if got != '' else ''}")

    def refused(self, what, act, *signs):
        try:
            act()
        except Refused as refusal:
            missing = [sign for sign in signs if sign not in refusal.reply]
            self.expect(f"{what} says {', '.join(missing)}", not missing, refusal.reply)
            return
        self.expect(f"{what} is refused", False, "it went through")

    def row(self, row):
        name = row["id"]
        act = getattr(self, row["kind"], None)
        if act is None:
            self.expect(f"{name} is a known kind of row", False, row["kind"])
        elif row["hidden"]:
            self.refused(f"{name} while hidden", lambda: self.touch(row), "hidden")
        elif row["locked"]:
            self.refused(f"{name} while locked", lambda: self.touch(row), "lock")
        elif name in OPENS_A_WINDOW and not self.windows:
            self.skipped.append(name)
        else:
            act(row)

    def touch(self, row):
        if row["kind"] == "button":
            self.remote.press(row["id"], confirmed=True)
        else:
            self.remote.set(row["id"], row.get("value"))

    def value_after(self, row, value):
        self.remote.set(row["id"], value, wait=0)
        return self.remote.get(row["id"])["value"]

    def back(self, row, value):
        if not row.get("live"):
            self.remote.reset(row["id"], wait=0)
            self.expect(f"{row['id']} resets", self.remote.get(row["id"])["default"])
        if row["kind"] == "text" and not value:
            return
        self.expect(f"{row['id']} goes back to {value}", self.value_after(row, value) == value)

    def toggle(self, row):
        for value in (not row["value"], row["value"], "on", "off"):
            got = self.value_after(row, value)
            self.expect(f"{row['id']} takes {value}", got == (value if isinstance(value, bool) else value == "on"), got)
        before = self.remote.get(row["id"])["value"]
        after = self.remote.press(row["id"], wait=0)["row"]["value"]
        self.expect(f"{row['id']} flips when pressed", after != before, after)
        self.refused(f"{row['id']} set to a word", lambda: self.remote.set(row["id"], "maybe"))
        self.back(row, row["value"])

    def slider(self, row):
        for value in (row["min"], row["max"]):
            got = self.value_after(row, value)
            self.expect(f"{row['id']} takes {value}", got is not None and abs(got - value) < 0.001, got)
        for value in (row["min"] - 1, row["max"] + 1, "lots"):
            self.refused(f"{row['id']} set to {value}", lambda: self.remote.set(row["id"], value))
        if row["value"] is not None:
            self.back(row, row["value"])

    def choice(self, row):
        if row["id"] == LAYOUT:
            return
        for index, name in enumerate(row["choices"]):
            for value in (index, name):
                got = self.value_after(row, value)
                self.expect(f"{row['id']} takes {value}", got == name, got)
        self.refused(f"{row['id']} set to an option it hasn't", lambda: self.remote.set(row["id"], "no such option"), "choices")
        if row["runs"]:
            self.remote.press(row["id"], wait=0)
            self.passed += 1
        self.back(row, row["value"])

    def text(self, row):
        got = self.value_after(row, "  Zażółć 7  ")
        self.expect(f"{row['id']} takes text", got == "Zażółć 7", got)
        self.refused(f"{row['id']} set to too much text", lambda: self.remote.set(row["id"], "x" * (row["limit"] + 1)))
        if row["blank"]:
            self.back(row, row["value"])
        else:
            self.refused(f"{row['id']} set to nothing", lambda: self.remote.set(row["id"], ""))
            self.expect(f"{row['id']} goes back", self.value_after(row, row["value"]) == row["value"])

    def button(self, row):
        if row["asks"]:
            self.refused(f"{row['id']} without a yes", lambda: self.remote.press(row["id"]), "question")
        reply = self.remote.press(row["id"], confirmed=True, wait=300)
        self.expect(f"{row['id']} is done", "working" not in reply["row"], reply)

    def readout(self, row):
        self.refused(f"{row['id']} set", lambda: self.remote.set(row["id"], 1))

    def group(self, row):
        self.refused(f"{row['id']} set", lambda: self.remote.set(row["id"], 1))

    def browser(self, row):
        name = row["id"]
        entries = self.remote.browse(name)["entries"]
        if not entries:
            self.skipped.append(f"{name}, it's empty")
            return
        for entry in (entries[0], entries[-1]):
            self.expect(f"{name} picks {entry['name']} by key", self.remote.pick(name, entry["key"])["key"] == entry["key"])
        names = [entry["name"].lower() for entry in entries]
        single = next((entry for entry in entries if names.count(entry["name"].lower()) == 1), None)
        if single:
            self.expect(f"{name} picks {single['name']} by name", self.remote.pick(name, single["name"])["key"] == single["key"])
        self.refused(f"{name} picks an entry it hasn't", lambda: self.remote.pick(name, "no such entry"))
        for second in (False, True):
            self.action(name, entries[0]["key"], second)

    def action(self, name, entry, second):
        which = "second" if second else "first"
        try:
            reply = self.remote.run(name, entry, second=second, wait=1000)
        except Refused as refusal:
            if "question" not in refusal.reply:
                self.skipped.append(f"{name}'s {which} action, {refusal}")
                return
            self.passed += 1
            reply = self.remote.run(name, entry, second=second, confirmed=True, wait=1000)
        self.expect(f"{name}'s {which} action is done", "working" not in reply["row"], reply)

    def menu(self):
        """Opens, moves around and closes the menu in both layouts."""
        pages = self.remote.list()
        for layout in ("keyboard", "controller"):
            self.expect(f"the {layout} layout is up", self.remote.layout(layout)["layout"] == layout)
            self.expect(f"the menu opens in the {layout} layout", self.remote.open()["open"])
            for page in pages:
                for tab in page["tabs"]:
                    at = self.remote.show(page["name"], tab["name"])
                    # A controller tab with nothing to show isn't listed.
                    empty = "browser" not in tab and all(row["hidden"] for s in tab["sections"] for row in s["rows"])
                    self.expect(f"{page['name']} / {tab['name']} is up in the {layout} layout",
                                empty or (at.get("page"), at.get("tab")) == (page["name"], tab["name"]), at)
            self.expect(f"the menu closes in the {layout} layout", not self.remote.close()["open"])
        self.remote.layout("auto")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", help="start this first and stop it after")
    parser.add_argument("--serve", action="store_true", help="the program is xtoffline, which has no window")
    parser.add_argument("--background", action="store_true", help="the program is xtsandbox, kept behind other windows")
    parser.add_argument("--mod")
    parser.add_argument("--windows", action="store_true")
    args, rest = parser.parse_known_args()

    program = None
    if args.exe:
        flags = ["--serve"] if args.serve else ["--background", "--welcomed"] if args.background else []
        program = subprocess.Popen([str(Path(args.exe).resolve()), *flags, *rest], stdout=subprocess.DEVNULL)
    began = time.monotonic()
    try:
        with Remote(args.mod, timeout=20) as remote:
            drive = Drive(remote, args.windows)
            if program and remote.status()["process"] != program.pid:
                sys.exit("another copy of the mod answered, close it first")
            rows = list(rows_of(remote.list()))
            for _, row in rows:
                try:
                    # Another row can have locked or hidden it since the list was made.
                    drive.row(remote.get(row["id"]))
                except Refused as refusal:
                    drive.failed.append(f"{row['id']}: {refusal}")
            if not args.serve:
                drive.menu()
    finally:
        if program:
            program.terminate()
            program.wait()

    for name in drive.skipped:
        print(f"left out {name}")
    for text in drive.failed:
        print(f"FAILED {text}")
    print(f"{len(rows)} rows, {drive.passed} checks passed, {len(drive.failed)} failed, {time.monotonic() - began:.0f} s")
    return 1 if drive.failed else 0


if __name__ == "__main__":
    sys.exit(main())
