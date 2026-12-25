"""Drives the menu of a running dev build through its pipe. It needs no window focus.

python dev/remote.py status
python dev/remote.py list [TEXT]                 every row, or the ones with TEXT in their id or name
python dev/remote.py get ID
python dev/remote.py set ID VALUE                on, off, a number, an option's name or text
python dev/remote.py reset ID
python dev/remote.py press ID [--yes]            --yes answers a button that asks first
python dev/remote.py browse ID [TEXT]            a browser's entries
python dev/remote.py pick ID ENTRY               by key or by name
python dev/remote.py run ID [ENTRY] [--second] [--count N|max] [--yes]
python dev/remote.py open | close
python dev/remote.py show PAGE [TAB]
python dev/remote.py layout auto|keyboard|controller
python dev/remote.py save FILE                   every browser's entries, for the shot program

--mod ID picks the game when more than one is running, like ThatAliensDarkDescentMod. --json prints the whole answer.
--wait MS is how long to wait for a result. A row's own options are rows too, so they're set by their own ids.
"""

import argparse
import json
import os
import sys
import time
from pathlib import Path

PIPES = "\\\\.\\pipe\\"
PREFIX = "xtkit."


class Refused(Exception):
    """The menu wouldn't do it. `reply` has the reason, like the lock or the question it asks."""

    def __init__(self, reply):
        super().__init__(reply.get("error", "refused"))
        self.reply = reply


def running():
    """The mods with an open pipe, by id."""
    return sorted(name[len(PREFIX):] for name in os.listdir(PIPES) if name.startswith(PREFIX))


class Remote:
    def __init__(self, mod=None, timeout=5.0):
        until = time.monotonic() + timeout
        while True:
            found = running()
            if mod is None and len(found) > 1:
                raise ConnectionError(f"more than one mod is running, pick one with --mod: {', '.join(found)}")
            name = mod or (found[0] if found else None)
            try:
                if name is None:
                    raise FileNotFoundError
                self.pipe = open(PIPES + PREFIX + name, "r+b", buffering=0)
                break
            # Not there yet, or another client has it.
            except OSError as error:
                if time.monotonic() > until:
                    raise ConnectionError(f"no dev build of {mod or 'a mod'} is listening ({error or 'no pipe'})") from None
                time.sleep(0.05)
        self.mod = name
        self.rest = b""

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close_pipe()

    def close_pipe(self):
        self.pipe.close()

    def ask(self, do, **rest):
        """One command. Raises Refused when the menu wouldn't do it."""
        command = {"do": do, **{key: value for key, value in rest.items() if value is not None}}
        self.pipe.write(json.dumps(command).encode() + b"\n")
        while b"\n" not in self.rest:
            part = self.pipe.read(65536)
            if not part:
                raise ConnectionError("the mod closed the pipe")
            self.rest += part
        line, self.rest = self.rest.split(b"\n", 1)
        reply = json.loads(line)
        if not reply.get("ok"):
            raise Refused(reply)
        return reply

    def status(self):
        return self.ask("status")

    def list(self):
        return self.ask("list")["pages"]

    def get(self, row):
        return self.ask("get", id=row)["row"]

    def set(self, row, value, wait=None):
        return self.ask("set", id=row, value=value, wait=wait)

    def reset(self, row, wait=None):
        return self.ask("reset", id=row, wait=wait)

    def press(self, row, confirmed=False, wait=None):
        return self.ask("press", id=row, confirmed=confirmed, wait=wait)

    def browse(self, browser, find=None, most=None):
        return self.ask("browse", id=browser, find=find, most=most)

    def pick(self, browser, entry):
        return self.ask("pick", id=browser, entry=entry)["picked"]

    def run(self, browser, entry=None, second=False, count=None, confirmed=False, wait=None):
        return self.ask("run", id=browser, entry=entry, second=second, count=count, confirmed=confirmed, wait=wait)

    def open(self):
        return self.ask("open")

    def close(self):
        return self.ask("close")

    def show(self, page, tab=None):
        return self.ask("show", page=page, tab=tab)

    def layout(self, name):
        return self.ask("layout", layout=name)

    def entries(self):
        return self.ask("entries")["lists"]


def rows_of(pages):
    """Every row the menu lists as (where, row), a row's options right after it."""
    def walk(where, row):
        yield where, row
        for option in row.get("options", []):
            yield from walk(where, option)

    for page in pages:
        for tab in page["tabs"]:
            where = f"{page['name']} / {tab['name']}"
            for section in tab["sections"]:
                for row in section["rows"] + section.get("header", []):
                    yield from walk(where, row)
            if "browser" in tab:
                yield from walk(where, tab["browser"])
                for row in tab["browser"]["controls"]:
                    yield from walk(where, row)


def line(row):
    text = f"{row['id']:<40} {row['kind']:<8} {row['shows'] or '-'}"
    if "min" in row:
        text += f"  ({row['min']:g} to {row['max']:g})"
    if row.get("choices"):
        text += f"  ({' | '.join(row['choices'][:8])}{' | ...' if len(row['choices']) > 8 else ''})"
    if row.get("asks"):
        text += "  asks first"
    if row["hidden"]:
        text += "  hidden"
    if row["locked"]:
        text += f"  locked: {row['lock']}"
    return text


def entry_line(entry):
    extra = [entry["detail"], entry["group"], entry["category"], entry["state"]]
    return f"{entry['key']:>20}  {entry['name']}  {' | '.join(part for part in extra if part)}"


def show(command, reply):
    if command == "list":
        place = None
        for where, row in reply:
            if where != place:
                place = where
                print(f"\n{place}")
            print("  " + line(row))
        return
    if command == "browse":
        for entry in reply["entries"]:
            print(entry_line(entry))
        print(f"{reply['matches']} entries")
        return
    if "row" in reply:
        print(line(reply["row"]))
    if "picked" in reply:
        picked = reply["picked"]
        print(entry_line(picked) + (f"  locked: {picked['lock']}" if picked["locked"] else ""))
        for row in picked["rows"]:
            print("  " + line(row))
    for toast in reply.get("toasts", []):
        print(f"toast {toast['kind']}: {toast['title']}{': ' if toast['title'] else ''}{toast['text']}")
    if "open" in reply:
        print(f"{reply['mod']} {reply['version']}, menu {'open' if reply['open'] else 'closed'}, {reply['layout']} layout, "
              f"{reply.get('page', 'page list')}{' / ' + reply['tab'] if 'tab' in reply else ''}")


def entry_of(text):
    """Digits are a key, anything else a name."""
    return int(text) if text is not None and text.isdigit() else text


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["status", "list", "get", "set", "reset", "press", "browse", "pick", "run", "open",
                                            "close", "show", "layout", "save"])
    parser.add_argument("words", nargs="*")
    parser.add_argument("--mod")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--yes", action="store_true")
    parser.add_argument("--second", action="store_true")
    parser.add_argument("--count")
    parser.add_argument("--wait", type=int)
    args = parser.parse_args()
    words = args.words
    least = {"get": 1, "set": 2, "reset": 1, "press": 1, "browse": 1, "pick": 2, "run": 1, "show": 1, "layout": 1, "save": 1}
    if len(words) < least.get(args.command, 0):
        parser.error(f"{args.command} needs more, see --help")
    word = lambda i: words[i] if len(words) > i else None

    try:
        with Remote(args.mod) as remote:
            if args.command == "list":
                pages = remote.list()
                if args.json:
                    reply = pages
                else:
                    find = (word(0) or "").lower()
                    reply = [(where, row) for where, row in rows_of(pages)
                             if find in row["id"].lower() or find in row["label"].lower()]
            elif args.command == "save":
                lists = remote.entries()
                Path(words[0]).write_text(json.dumps(lists, indent=1, ensure_ascii=False), encoding="utf-8")
                print(f"{sum(map(len, lists.values()))} entries of {len(lists)} browsers in {words[0]}")
                return 0
            elif args.command == "get":
                reply = remote.ask("get", id=words[0])
            elif args.command == "set":
                reply = remote.set(words[0], " ".join(words[1:]), args.wait)
            elif args.command == "reset":
                reply = remote.reset(words[0], args.wait)
            elif args.command == "press":
                reply = remote.press(words[0], args.yes, args.wait)
            elif args.command == "browse":
                reply = remote.browse(words[0], word(1))
            elif args.command == "pick":
                reply = {"picked": remote.pick(words[0], entry_of(words[1]))}
            elif args.command == "run":
                count = int(args.count) if args.count and args.count.isdigit() else args.count
                reply = remote.run(words[0], entry_of(word(1)), args.second, count, args.yes, args.wait)
            elif args.command == "show":
                reply = remote.show(words[0], word(1))
            elif args.command == "layout":
                reply = remote.layout(words[0])
            else:
                reply = remote.ask(args.command)
            if args.json:
                print(json.dumps(reply, indent=1, ensure_ascii=False))
            else:
                show(args.command, reply)
    except Refused as refused:
        if args.json:
            print(json.dumps(refused.reply, indent=1, ensure_ascii=False))
        else:
            print(f"refused: {refused}")
            if "question" in refused.reply:
                print(f"  it asks: {refused.reply['question']}")
            for entry in refused.reply.get("entries", []):
                print(entry_line(entry))
        return 1
    except ConnectionError as error:
        print(error)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
