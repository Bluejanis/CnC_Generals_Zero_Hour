import unittest

from raptor_sorties import summarize


class RaptorLogTest(unittest.TestCase):
    def test_target_change_and_delayed_kill(self):
        rows, losses = summarize([
            "GX_FLIGHT 20 2 3 10 9 Tank",
            "GX_FLIGHT 21 2 3 11 9 Tank",
            "GX_FLIGHT 22 2 3 12 8 Tank",
            "GX_DEATH 23 4 9 11 Tank",
            "GX_DEATH 24 2 3 30 AirF_AmericaJetRaptor",
        ])
        self.assertEqual([(r["missiles"], r["kill"], r["lost_within_20s"])
                          for r in rows], [(2, 1, 0), (1, 0, 1)])
        self.assertEqual(losses, {"3": "2"})

    def test_gaps_and_unrelated_kill(self):
        rows, _ = summarize([
            "GX_FLIGHT 1 2 3 10 9 Tank",
            "GX_FLIGHT 91 2 3 11 9 Tank",
            "GX_FLIGHT 182 2 3 12 9 Tank",
            "GX_DEATH 190 4 9 13 Tank",
            "GX_DEATH 800 2 3 30 AmericaJetRaptor",
        ])
        self.assertEqual([r["missiles"] for r in rows], [2, 1])
        self.assertFalse(any(r["kill"] or r["lost_within_20s"] for r in rows))


if __name__ == "__main__":
    unittest.main()
