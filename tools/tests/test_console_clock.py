"""The console's loop measures with a clock that never goes back (platform/3ds/clock3ds.h)."""
import re
import unittest
from pathlib import Path

PLATFORM = Path(__file__).resolve().parents[2] / "platform"
MAIN = PLATFORM / "flash" / "main_3ds.c"
WALL_CLOCK = ("uint32_t seed =", "As3_dateStart =")  # the only uses of the date and time itself


class ConsoleClock(unittest.TestCase):
    def test_no_time_is_measured_with_the_date(self):
        wrong = []
        for file in [MAIN, *sorted((PLATFORM / "3ds").glob("*.[ch]"))]:
            text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), file.read_text(encoding="utf8"), flags=re.S)
            wrong += [f"{file.name}:{i}: {x.strip()}" for i, x in enumerate(text.splitlines(), 1)
                      if "osGetTime(" in x and not any(w in x for w in WALL_CLOCK)]
        self.assertEqual(wrong, [], "osGetTime can go back: use clock_ms")

    def test_the_date_is_still_the_date(self):
        text = MAIN.read_text(encoding="utf8")
        made = re.findall(r"As3_dateStart = ([^;]*2208988800000ULL[^;]*);", text)
        self.assertEqual(len(made), 2, "at the start, and after the HOME menu")
        for how in made:
            self.assertIn("osGetTime()", how)

    def test_the_log_says_why_the_game_was_left(self):
        text = MAIN.read_text(encoding="utf8")
        for how in ("the system: closed from the HOME menu", "START + SELECT", "the end of the script"):
            self.assertRegex(text, 'leftBy = "' + re.escape(how))
        self.assertIn('"left by %s\\n", leftBy', text)


if __name__ == "__main__":
    unittest.main()
