"""Measure AI behaviour in headless matches.

make:    python scripts/qa/ai_match.py make human.rep ai.rep --frames 54000 [--map maps/defcon6 --map-crc 68DD8DCB
         --map-size 191279] [--slots "HTigerWare,0,0,TT,4,13,-1,0,1:CX,-1,13,-1,0:..."]
         Keeps the header of a recorded match, drops every order and plays to the given frame.
         The human seat idles. Slots use the replay format: CX Maverick, CR Rush, CH hard AI.
run:     GeneralsXZH.exe -headless -aiTrace -assetPath <ZH> -replay <ai.rep> > match.log
summary: python scripts/qa/ai_match.py summary match.log
"""
import argparse
import collections
import re
import struct
import sys

CRC_RECORD = 0x447


def make_replay(data, frames, map_path=None, map_crc=None, map_size=None, slots=None):
    start = data.index(b"GX=") if b"GX=" in data else data.index(b"M=")
    end = data.index(b"\0", start)
    options = data[start:end]
    if map_path:
        options = re.sub(rb"M=[0-9a-fA-F]{2}[^;]*;", b"M=07" + map_path.encode() + b";", options)
        options = re.sub(rb"MC=[^;]*;", b"MC=" + map_crc.encode() + b";", options)
        options = re.sub(rb"MS=[^;]*;", b"MS=" + str(map_size).encode() + b";", options)
    if slots:
        options = re.sub(rb"S=H[^;]*;", b"S=" + slots.encode() + b";", options)
    record = data.find(struct.pack("<I", CRC_RECORD), end)
    if record < 4:
        raise ValueError("the replay has no checksum record to copy")
    body = data[record:record + 15]
    # Checksums only at the end: the recorded ones belong to the human match.
    tail = b"".join(struct.pack("<I", frame) + body for frame in (frames - 10, frames))
    return data[:start] + options + data[end:record - 4] + tail


def summarize(lines):
    losses = collections.Counter()
    kills = collections.Counter()
    events = collections.defaultdict(collections.Counter)
    for line in lines:
        parts = line.split()
        if not parts or not parts[0].startswith("GX_"):
            continue
        if parts[0] == "GX_DEATH" and len(parts) == 7:
            _, _, victim, _, _, killer, _ = parts
            losses[victim] += 1
            if killer not in ("-1", victim):
                kills[killer] += 1
        elif len(parts) > 2:
            events[parts[0]][parts[2]] += 1
    return losses, kills, events


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    make = commands.add_parser("make")
    make.add_argument("source")
    make.add_argument("target")
    make.add_argument("--frames", type=int, default=54000)
    make.add_argument("--map")
    make.add_argument("--map-crc")
    make.add_argument("--map-size", type=int)
    make.add_argument("--slots")
    summary = commands.add_parser("summary")
    summary.add_argument("log")
    args = parser.parse_args()

    if args.command == "make":
        with open(args.source, "rb") as source:
            data = make_replay(source.read(), args.frames, args.map, args.map_crc, args.map_size, args.slots)
        with open(args.target, "wb") as target:
            target.write(data)
        return
    with open(args.log, encoding="utf-8", errors="replace") as log:
        losses, kills, events = summarize(log)
    players = sorted(set(losses) | set(kills) | {p for counts in events.values() for p in counts}, key=int)
    print("player", "lost", "killed", *sorted(events), sep="\t")
    for player in players:
        print(player, losses[player], kills[player], *(events[e][player] for e in sorted(events)), sep="\t")


if __name__ == "__main__":
    sys.exit(main())
