"""Report Raptor firing passes from one GeneralsX headless replay log.

Usage: python scripts/qa/raptor_sorties.py match.log > passes.csv
A pass starts at first launch, a target change, or a gap of more than 3s.
Only a death credited to this launcher or its missile counts as a kill.
Aircraft losses within 20s of the last missile are flagged separately.
This is a combat log, not a record of aborted takeoffs or runway landings.
"""
import argparse
import csv
import sys


def summarize(lines, fps=30):
    passes = []
    latest = {}
    missiles = {}
    losses = {}
    for line in lines:
        parts = line.split()
        if len(parts) == 7 and parts[0] == "GX_FLIGHT":
            _, tick, player, plane, missile, target, name = parts
            tick = int(tick)
            row = latest.get(plane)
            if not row or target != row["target"] or tick - row["last"] > 3 * fps:
                row = dict(player=player, plane=plane, first=tick, last=tick,
                           target=target, name=name, missiles=0, kill=0, lost_within_20s=0)
                latest[plane] = row
                passes.append(row)
            row["last"] = tick
            row["missiles"] += 1
            missiles[missile] = row
        elif len(parts) == 6 and parts[0] == "GX_DEATH":
            _, tick, player, victim, source, name = parts
            tick = int(tick)
            if name.endswith("JetRaptor"):
                losses[victim] = player
                row = latest.get(victim)
                if row and tick - row["last"] <= 20 * fps:
                    row["lost_within_20s"] = 1
            row = missiles.get(source) or latest.get(source)
            if (row and row["target"] == victim and row["player"] != player
                    and tick - row["last"] <= 10 * fps):
                row["kill"] = 1
    return passes, losses


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--fps", type=int, choices=(30, 60), default=30)
    args = parser.parse_args()
    with open(args.log, encoding="utf-8", errors="replace") as stream:
        passes, losses = summarize(stream, args.fps)
    if passes:
        writer = csv.DictWriter(sys.stdout, fieldnames=list(passes[0]))
        writer.writeheader()
        writer.writerows(passes)
    print(len(passes), "passes,", sum(r["kill"] for r in passes), "target kills,",
          len(losses), "total Raptors lost,", sum(r["lost_within_20s"] for r in passes),
          "lost within 20s of firing", file=sys.stderr)
