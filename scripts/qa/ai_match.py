"""Measure AI behaviour in headless matches.

make:    python scripts/qa/ai_match.py make human.rep ai.rep --frames 54000 [--map maps/defcon6 --map-crc 68DD8DCB
         --map-size 191279] [--slots "HTigerWare,0,0,TT,4,13,-1,0,1:CX,-1,13,-1,0:..."]
         Keeps the header of a recorded match, drops every order and plays to the given frame.
         The human seat idles. Slots use the replay format: CX Maverick, CR Rush, CH hard AI.
run:     GeneralsXZH.exe -headless -aiTrace -assetPath <ZH> -replay <ai.rep> > match.log
summary: python scripts/qa/ai_match.py summary match.log
bench:   python scripts/qa/ai_match.py bench --exe <GeneralsXZH.exe> --asset-path <ZH> --out bench/1.6.5
         [--baseline bench/1.6.4] [replays...]
         Plays the bench replays (default: scripts/qa/bench/*.rep) one after another and writes a
         summary per replay, with the change against the baseline run. One at a time: a loaded
         machine plays some matches differently.
"""
import argparse
import collections
import glob
import os
import re
import struct
import subprocess
import sys

BENCH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "bench")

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
        # Other output can land in the middle of a line.
        if len(parts) < 3 or not parts[0].startswith("GX_") or not parts[2].lstrip("-").isdigit():
            continue
        if parts[0] == "GX_DEATH" and len(parts) == 7:
            _, _, victim, _, _, killer, _ = parts
            losses[victim] += 1
            if killer not in ("-1", victim):
                kills[killer] += 1
        else:
            events[parts[0]][parts[2]] += 1
    return losses, kills, events


def table(lines):
    losses, kills, events = summarize(lines)
    players = sorted(set(losses) | set(kills) | {p for counts in events.values() for p in counts}, key=int)
    names = sorted(events)
    rows = {p: [losses[p], kills[p], *(events[e][p] for e in names)] for p in players}
    return ["lost", "killed", *names], rows


def compare(columns, rows, base_columns, base_rows):
    """Each cell as now, with the change against the baseline where it has one."""
    lines = ["\t".join(["player", *columns])]
    for player, values in rows.items():
        old = dict(zip(base_columns, base_rows.get(player, [])))
        cells = [f"{v} ({v - old[c]:+d})" if c in old and v != old[c] else str(v) for c, v in zip(columns, values)]
        lines.append("\t".join([player, *cells]))
    return lines


def read_tsv(path):
    with open(path, encoding="utf-8") as tsv:
        header, *body = [line.rstrip("\n").split("\t") for line in tsv]
    return header[1:], {row[0]: [int(v) for v in row[1:]] for row in body}


def bench(args):
    os.makedirs(args.out, exist_ok=True)
    for replay in args.replays or sorted(glob.glob(os.path.join(BENCH, "*.rep"))):
        name = os.path.splitext(os.path.basename(replay))[0]
        log = os.path.join(args.out, name + ".log")
        with open(log, "w", encoding="utf-8") as output:
            subprocess.run([args.exe, "-headless", "-aiTrace", "-assetPath", args.asset_path,
                            "-replay", os.path.abspath(replay)], cwd=os.path.dirname(os.path.abspath(args.exe)),
                           stdout=output, stderr=subprocess.STDOUT, timeout=args.timeout, check=False)
        with open(log, encoding="utf-8", errors="replace") as lines:
            columns, rows = table(lines)
        with open(os.path.join(args.out, name + ".tsv"), "w", encoding="utf-8") as tsv:
            tsv.write("\n".join(compare(columns, rows, [], {})) + "\n")
        base = os.path.join(args.baseline, name + ".tsv") if args.baseline else None
        base_columns, base_rows = read_tsv(base) if base and os.path.exists(base) else ([], {})
        print(f"== {name}")
        print("\n".join(compare(columns, rows, base_columns, base_rows)))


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
    run = commands.add_parser("bench")
    run.add_argument("--exe", required=True)
    run.add_argument("--asset-path", required=True)
    run.add_argument("--out", required=True)
    run.add_argument("--baseline")
    run.add_argument("--timeout", type=int, default=1800)
    run.add_argument("replays", nargs="*")
    args = parser.parse_args()

    if args.command == "make":
        with open(args.source, "rb") as source:
            data = make_replay(source.read(), args.frames, args.map, args.map_crc, args.map_size, args.slots)
        with open(args.target, "wb") as target:
            target.write(data)
        return
    if args.command == "bench":
        bench(args)
        return
    with open(args.log, encoding="utf-8", errors="replace") as log:
        columns, rows = table(log)
    print("\n".join(compare(columns, rows, [], {})))


if __name__ == "__main__":
    sys.exit(main())
