import struct
import unittest

from ai_match import compare, make_replay, summarize


class SummaryTest(unittest.TestCase):
    def test_counts_kills_by_the_killer_and_not_self_inflicted_deaths(self):
        losses, kills, events = summarize([
            "GX_DEATH 100 3 501 777 5 Tank_ChinaTankGattling",
            "GX_DEATH 120 5 502 502 5 Slth_GLAInfantryRebel",
            "GX_DEATH 130 5 503 0 -1 Slth_GLAInfantryRebel",
            "GX_RAID 140 5 600 501 3 AirF_AmericaJetRaptor",
            "noise",
            "GX_FLIGHT [DeepCRC] frame=53450",
        ])
        self.assertEqual(losses, {"3": 1, "5": 2})
        self.assertEqual(kills, {"5": 1})
        self.assertEqual(events, {"GX_RAID": {"5": 1}})


class CompareTest(unittest.TestCase):
    def test_shows_the_change_against_the_baseline_by_column_name(self):
        lines = compare(["lost", "GX_RAID"], {"3": [10, 4], "5": [2, 0]},
                        ["GX_RAID", "lost"], {"3": [1, 12]})

        self.assertEqual(lines, ["player\tlost\tGX_RAID", "3\t10 (-2)\t4 (+3)", "5\t2\t0"])


class ReplayTest(unittest.TestCase):
    def test_keeps_the_header_and_moves_the_checksums_to_the_end(self):
        record = struct.pack("<I", 0x447) + bytes(range(11))
        header = b"head GX=172;M=03maps/a;MC=1;MS=2;S=HMe,0:CX,-1:;\0rest"
        human = header + struct.pack("<I", 31) + record + struct.pack("<I", 900) + record

        replay = make_replay(human, 5000, "maps/b", "AB", 7, "HMe,0:CR,-1:")

        self.assertEqual(replay, b"head GX=172;M=07maps/b;MC=AB;MS=7;S=HMe,0:CR,-1:;\0rest"
                         + struct.pack("<I", 4990) + record + struct.pack("<I", 5000) + record)


if __name__ == "__main__":
    unittest.main()
