#!/usr/bin/env python3
"""Checks a xenia-edge checkout for the room protocol this project implements.

    python tests/check_upstream.py PATH_TO_XENIA_EDGE

Each line below is something src/room.c and src/nostr.c depend on, as xenia-edge's source spells it. When one is
no longer found, the protocol may have changed there: read the file's history, change this project to match, then
change the line here. Exit code 0 when everything was found.
"""
import pathlib
import re
import sys

ROOM = "src/xenia/net/live_room.cc"
EXPECTED = [
    (ROOM, r"kSignalKind = 23360\b", "the events' kind"),
    (ROOM, r"kFreshSeconds = 60\b", "how old an event may be"),
    (ROOM, r"kHelloReplyGap = std::chrono::seconds\(2\)", "the gap between replies to newcomers"),
    (ROOM, r'"xenia room tag"', "the label the room's tag is derived with"),
    (ROOM, r'"xenia room key"', "the label the room's key is derived with"),
    (ROOM, r'Key\("t"\)', "the signal's type field"),
    (ROOM, r'Key\("from"\)', "the signal's sender field"),
    (ROOM, r'Key\("to"\)', "the signal's addressee field"),
    (ROOM, r'Key\("sdp"\)', "the signal's description field"),
    (ROOM, r'type == "hello"', "the hello signal"),
    (ROOM, r'type == "offer"', "the offer signal"),
    (ROOM, r'type == "answer"', "the answer signal"),
    (ROOM, r'type == "bye"', "the bye signal"),
]
# This project's own kind of event (src/directory.h) must stay one xenia-edge does not use.
OWN_KIND = "31360"
NET = "src/xenia/net"


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    root = pathlib.Path(sys.argv[1])
    missing = 0
    texts = {}
    for path, pattern, what in EXPECTED:
        if path not in texts:
            file = root / path
            texts[path] = file.read_text(encoding="utf-8", errors="replace") if file.is_file() else None
        if texts[path] is None:
            print(f"MISSING FILE  {path}")
            return 1
        found = re.search(pattern, texts[path]) is not None
        missing += not found
        print(f"{'ok     ' if found else 'CHANGED'}  {what}: {pattern}")
    for file in sorted((root / NET).glob("*")):
        if file.is_file() and re.search(rf"\b{OWN_KIND}\b", file.read_text(encoding="utf-8", errors="replace")):
            print(f"CLASH    {file.name} uses kind {OWN_KIND}, the kind of this project's directory entries")
            missing += 1
    print("the room protocol is as this project knows it" if not missing else f"{missing} thing(s) changed upstream")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
