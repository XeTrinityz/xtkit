"""Runs a mod's own list of checks in the running game and writes down what was seen working.

python E:/Games/xtkit/dev/checks.py                  from the mod's folder, with the game running
python E:/Games/xtkit/dev/checks.py --ask            also asks you the questions only a person can answer
python E:/Games/xtkit/dev/checks.py --only player    the rows with that in their id, printed and not written

The list is dev/checks.toml in the mod and the results go to build/checks.md. A row that took its value isn't proof
that anything happened in the game, so the two are kept apart:

  seen working     it was used and its proof held after, and didn't before
  partly checked   it was used and nothing went wrong, but nothing proved it did its job
  never run        no check for it, or it was locked, hidden or refused

A check is a table with a row and one thing to do to it. Without a proof it can only ever be partly checked.

  [[check]]
  row = "player.god"
  set = true
  proof = { ask = "Shoot yourself. Does health stay up?" }

  [[check]]
  row = "money.give"
  press = true
  confirmed = true
  proof = { row = "money.now", changes = true }

  [[check]]
  row = "items.spawn"
  run = "Medkit"                 an entry's key or name, with second = true and count = 5 when needed
  proof = { row = "items.count", above = 0 }

A proof is one of these. `within` is how many ms it gets, 3000 when left out.

  { row = ID, is = VALUE }       the row's value, or the text it shows
  { row = ID, changes = true }
  { row = ID, above = N }        or below = N
  { command = "python x.py" }    from the mod's folder, exit code 0 is a yes
  { ask = "..." }                only with --ask

The proof's row has to read the game, so it's a readout or a live value. A setting only repeats what it was told and is
turned down as proof. So is a row that changes by itself, like a clock, when all it has to do is change. The menu is
opened for the run, since that's when those rows are read.
"""

import argparse
import re
import subprocess
import sys
import time
import tomllib
from datetime import datetime
from pathlib import Path

from remote import Refused, Remote, rows_of

SEEN, PARTLY, NEVER, WRONG = "Seen working", "Partly checked", "Never run", "Went wrong"
ACTIONS = ("set", "press", "run")
PROOFS = ("is", "changes", "above", "below")
# The kit reads a readout once a second, so one that's younger than this may still show what was there before.
FRESH = 1.2


class BadList(Exception):
    pass


def load(path):
    checks = tomllib.loads(path.read_text(encoding="utf-8")).get("check", [])
    for check in checks:
        name = check.get("row")
        if not name:
            raise BadList("a check has no row")
        if sum(action in check for action in ACTIONS) != 1:
            raise BadList(f"{name} needs exactly one of {', '.join(ACTIONS)}")
        proof = check.get("proof")
        if proof is not None:
            if sum(kind in proof for kind in ("row", "command", "ask")) != 1:
                raise BadList(f"{name}'s proof needs exactly one of row, command, ask")
            if "row" in proof and sum(kind in proof for kind in PROOFS) != 1:
                raise BadList(f"{name}'s proof needs exactly one of {', '.join(PROOFS)}")
    return checks


def number(row):
    """What a row reads as a number. A readout only has text, like "120 m"."""
    value = row.get("value")
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        return value
    found = re.search(r"-?\d+(?:\.\d+)?", (row["shows"] or "").replace(",", ""))
    return float(found.group()) if found else None


def holds(proof, row, before):
    if "changes" in proof:
        return (row["shows"], row.get("value")) != (before["shows"], before.get("value"))
    if "is" in proof:
        return proof["is"] in (row.get("value"), row["shows"])
    value = number(row)
    return value is not None and (value > proof["above"] if "above" in proof else value < proof["below"])


class Runner:
    def __init__(self, remote, folder, ask):
        self.remote = remote
        self.folder = folder
        self.ask = ask

    def act(self, check):
        name = check["row"]
        if "set" in check:
            return self.remote.set(name, check["set"], check.get("wait"))
        if "press" in check:
            return self.remote.press(name, check.get("confirmed", False), check.get("wait"))
        return self.remote.run(name, check["run"], check.get("second", False), check.get("count"),
                               check.get("confirmed", False), check.get("wait"))

    def back(self, row):
        """The value it had before the check."""
        if row.get("value") is None or row["kind"] not in ("toggle", "slider", "choice", "text"):
            return
        if row["value"] == "":
            self.remote.reset(row["id"], 0)
        else:
            self.remote.set(row["id"], row["value"], 0)

    def command(self, text):
        return subprocess.run(text, shell=True, cwd=self.folder, stdout=subprocess.DEVNULL).returncode == 0

    def prove(self, proof, before):
        """(result, why) once the check's action has gone through."""
        if proof is None:
            return PARTLY, "it took it, and the check has no proof"
        if "ask" in proof:
            if not self.ask:
                return PARTLY, "it took it, and the proof needs a person (--ask)"
            answer = input(f"  {proof['ask']} [y/n, Enter if you can't tell] ").strip().lower()
            if answer.startswith("y"):
                return SEEN, f"you said yes to: {proof['ask']}"
            return (WRONG, f"you said no to: {proof['ask']}") if answer.startswith("n") else (PARTLY, "nobody could tell")
        until = time.monotonic() + proof.get("within", 3000) / 1000
        while True:
            if "command" in proof:
                if self.command(proof["command"]):
                    return SEEN, f"`{proof['command']}` said yes"
                now = "it said no"
            else:
                row = self.remote.get(proof["row"])
                if holds(proof, row, before):
                    return SEEN, f"{proof['row']} went from {before['shows'] or 'nothing'} to {row['shows'] or 'nothing'}"
                now = f"{proof['row']} still shows {row['shows'] or 'nothing'}"
            if time.monotonic() > until:
                return WRONG, f"it took it, but {now}"
            time.sleep(0.1)

    def run(self, check):
        proof = check.get("proof")
        before = None
        weak = None
        if proof and "row" in proof:
            time.sleep(FRESH)
            first = self.remote.get(proof["row"])
            before = first
            if "changes" in proof:
                time.sleep(FRESH)
                before = self.remote.get(proof["row"])
            if before["kind"] != "readout" and not before.get("live"):
                weak = f"{proof['row']} is a setting and doesn't read the game, so it proves nothing"
            elif "changes" in proof and holds(proof, before, first):
                weak = f"{proof['row']} changes by itself, so it proves nothing"
            elif "changes" not in proof and holds(proof, before, before):
                weak = f"{proof['row']} already showed {before['shows']} before, so it proves nothing"
        elif proof and "command" in proof and self.command(proof["command"]):
            weak = "the proof already held before, so it proves nothing"

        row = self.remote.get(check["row"])
        try:
            reply = self.act(check)
        except Refused as refusal:
            return NEVER, str(refusal)
        try:
            errors = [toast["text"] or toast["title"] for toast in reply["toasts"] if toast["kind"] == "error"]
            if errors:
                return WRONG, f"it said: {errors[0]}"
            return (PARTLY, f"it took it, but {weak}") if weak else self.prove(proof, before)
        finally:
            self.back(row)


def report(status, rows, results):
    """Markdown with every row the menu has under one heading."""
    # The worst of a row's checks is what it gets, so one good check can't cover for a bad one.
    order = [WRONG, NEVER, PARTLY, SEEN]
    lists = {heading: [] for heading in (WRONG, SEEN, PARTLY, NEVER)}
    for where, row in rows:
        found = results.get(row["id"])
        if not found:
            if row["kind"] not in ("group", "readout"):
                lists[NEVER].append((where, row, "no check for it"))
            continue
        worst = min((result for result, _ in found), key=order.index)
        lists[worst].append((where, row, ". ".join(why for _, why in found)))
    text = [f"# Checks, {status['mod']} {status['version']}", "",
            f"Run on {datetime.now():%Y-%m-%d %H:%M}. " + ", ".join(f"{len(rows)} {name.lower()}" for name, rows in lists.items()) + "."]
    for heading, entries in lists.items():
        if entries:
            text += ["", f"## {heading}", ""] + [f"- {where}, {row['label']} (`{row['id']}`). {why}" for where, row, why in entries]
    return "\n".join(text) + "\n", {heading: len(entries) for heading, entries in lists.items()}


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", nargs="?", default=".", type=Path, help="the mod's folder")
    parser.add_argument("--list", type=Path, help="another list than dev/checks.toml")
    parser.add_argument("--out", type=Path, help="another file than build/checks.md")
    parser.add_argument("--mod")
    parser.add_argument("--only", default="")
    parser.add_argument("--ask", action="store_true")
    args = parser.parse_args()
    folder = args.folder.resolve()
    out = args.out or folder / "build" / "checks.md"
    try:
        checks = load(args.list or folder / "dev" / "checks.toml")
        with Remote(args.mod) as remote:
            rows = list(rows_of(remote.list()))
            known = {row["id"] for _, row in rows}
            unknown = [check["row"] for check in checks if check["row"] not in known]
            unknown += [check["proof"]["row"] for check in checks if check.get("proof", {}).get("row", check["row"]) not in known]
            if unknown:
                raise BadList(f"the menu has no {', '.join(unknown)}")
            runner = Runner(remote, folder, args.ask)
            results = {}
            was_open = remote.status()["open"]
            reads = any("row" in check.get("proof", {}) for check in checks if args.only in check["row"])
            if reads and not was_open:
                remote.open()
            try:
                for check in checks:
                    if args.only not in check["row"]:
                        continue
                    print(check["row"])
                    result, why = runner.run(check)
                    print(f"  {result.lower()}: {why}")
                    results.setdefault(check["row"], []).append((result, why))
            finally:
                if reads and not was_open:
                    remote.close()
            text, counts = report(remote.status(), rows, results)
    except (BadList, Refused, ConnectionError, FileNotFoundError, tomllib.TOMLDecodeError) as error:
        print(error)
        return 2
    if not args.only:
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(text, encoding="utf-8")
        print(", ".join(f"{count} {name.lower()}" for name, count in counts.items()) + f". Written to {out}")
    return 1 if any(result == WRONG for found in results.values() for result, _ in found) else 0


if __name__ == "__main__":
    sys.exit(main())
