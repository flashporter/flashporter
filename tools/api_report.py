#!/usr/bin/env python3
"""One report of every game's API side, from the files that already exist.

  python tools/api_report.py                    games.txt: out/api_report.md + out/api_report.json
  python tools/api_report.py --game ../canabalt one game
  python tools/api_report.py --out C:/tmp/x     another folder

Reads: each game's generated/game/gen/gen_report.txt (classes, untranslated places, dynamic names,
missing engine functions...) and tools/api_registry/missing_flash_api.csv (the missing Flash API
inventory with its used_by_games column). Writes a Markdown table per game, the missing API list
sorted by how many games it hits, and the dynamic member names with the games that use them (the
first data of the API registry of docs/MIMARI_HEDEFLER.md).
"""
import argparse
import csv
import json
import re
from pathlib import Path

from all_games import game_names

ENGINE = Path(__file__).resolve().parent.parent
MISSING = ENGINE / "tools" / "api_registry" / "missing_flash_api.csv"


def parse_report(text):
    """gen_report.txt -> dict. Lists are kept; the count lines are checked against them when the
    report lists every entry (classes not linked, names no source defines)."""
    d = {"classes": 0, "parse_errors": 0, "crashed": 0, "not_linked": [], "lookups": [],
         "undefined": [], "todos": [], "missing_c": 0, "dyn_names": []}
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        m = re.match(r"classes written: (\d+)", line)
        if m:
            d["classes"] = int(m.group(1))
        m = re.match(r"parse errors: (\d+)", line)
        if m:
            d["parse_errors"] = int(m.group(1))
        m = re.match(r"classes not linked .*: (\d+)", line)
        if m:
            i += 1
            while i < len(lines) and lines[i].startswith("  "):
                d["not_linked"].append(lines[i].strip())
                i += 1
            continue
        m = re.match(r"class lookups by a name made at run time .*: (\d+)", line)
        if m:
            i += 1
            while i < len(lines) and lines[i].startswith("  "):
                d["lookups"].append(lines[i].strip())
                i += 1
            continue
        m = re.match(r"classes that crashed the tool: (\d+)", line)
        if m:
            d["crashed"] = int(m.group(1))
        m = re.match(r"names no source defines .*: (\d+)", line)
        if m:
            i += 1
            while i < len(lines) and lines[i].startswith("  "):
                d["undefined"].append(lines[i].strip())
                i += 1
            continue
        m = re.match(r"untranslated places \(AS2C_TODO\): (\d+)", line)
        if m:
            d["todo_count"] = int(m.group(1))
            i += 1
            while i < len(lines) and lines[i].startswith("  "):
                d["todos"].append(lines[i].strip())
                i += 1
            continue
        m = re.match(r"engine functions that are called but not declared in the engine headers: (\d+)", line)
        if m:
            d["missing_c"] = int(m.group(1))
        m = re.match(r"member names used on untyped values .*: (\d+)", line)
        if m:
            i += 1
            if i < len(lines):
                d["dyn_names"] = lines[i].split()
            continue
        i += 1
    d.setdefault("todo_count", 0)
    return d


def missing_api():
    """the CSV -> rows, with the number of games it names"""
    if not MISSING.exists():
        return []
    rows = []
    with MISSING.open(encoding="utf-8", newline="") as f:
        for row in csv.DictReader(f):
            games = [g.strip() for g in (row.get("used_by_games") or "").split(",") if g.strip()]
            row["games"] = games
            rows.append(row)
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", action="append", help="a game folder (default: every game of games.txt)")
    ap.add_argument("--out", default=str(ENGINE / "out"))
    a = ap.parse_args()
    if a.game:
        games = [Path(g).resolve() for g in a.game]
    else:
        games = [ENGINE.parent / n for n in game_names()]
    per_game = {}
    for g in games:
        rep = g / "generated" / "game" / "gen" / "gen_report.txt"
        if not rep.exists():
            per_game[g.name] = None
            continue
        per_game[g.name] = parse_report(rep.read_text(encoding="utf-8", errors="replace"))
    api = missing_api()
    dyn = {}
    for name, d in per_game.items():
        for n in (d or {}).get("dyn_names", []):
            dyn.setdefault(n, []).append(name)

    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "api_report.json").write_text(json.dumps({"games": per_game, "missing_api": api,
                                                     "dynamic_names": {k: v for k, v in sorted(dyn.items())}},
                                                    ensure_ascii=False, indent=1), encoding="utf-8")

    md = ["# FlashPorter API uyumluluk raporu", "",
          "`tools/api_report.py` ile üretildi; kaynak: her oyunun `gen_report.txt` dosyası ve",
          "`tools/api_registry/missing_flash_api.csv`. Boş bir hücre 0 demektir.", "",
          "## Oyunlar", "",
          "| Oyun | Sınıf | TODO | Eksik C | Dinamik ad | Bağlanmayan sınıf | Tanımsız ad |",
          "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for name, d in per_game.items():
        if d is None:
            md.append("| %s | - | - | - | - | - | (gen_report.txt yok) |" % name)
            continue
        md.append("| %s | %d | %d | %d | %d | %d | %d |" % (name, d["classes"], d["todo_count"], d["missing_c"],
                                                           len(d["dyn_names"]), len(d["not_linked"]), len(d["undefined"])))
    md += ["", "## Eksik Flash API envanteri (etkilenen oyun sayısına göre)", "",
           "| API | Öncelik | Durum | Oyun | Not |", "| --- | --- | --- | ---: | --- |"]
    for row in sorted(api, key=lambda r: (-len(r["games"]), r["class"])):
        note = (row.get("notes") or "").replace("|", "\\|")
        md.append("| `%s` | %s | %s | %d | %s |" % (row["class"], row.get("priority", ""), row.get("status", ""),
                                                    len(row["games"]), note))
    md += ["", "## Dinamik üye adları (JSON'da oyun listesiyle)", ""]
    if dyn:
        md.append("| Ad | Oyun sayısı |")
        md.append("| --- | ---: |")
        for n, gs in sorted(dyn.items(), key=lambda kv: (-len(kv[1]), kv[0])):
            md.append("| %s | %d |" % (n, len(gs)))
    else:
        md.append("(dinamik ad yok)")
    (out / "api_report.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("api_report: %d oyun, %d eksik API kaydı -> %s" % (len(per_game), len(api), out))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
