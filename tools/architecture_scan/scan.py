#!/usr/bin/env python3
"""Index a FlashPorter working tree for an architecture review. No project code is executed."""
import argparse
import ast
from bisect import bisect_left
from collections import Counter
import csv
from datetime import datetime, timezone
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import tokenize


SOURCE = set((".as .py .c .h .inc .pica .cmd .ps1 .html .yml .yaml .cpp .cc .cxx "
              ".m .js .ts .sh .s .hpp .asm .inl .bat .rs .lua").split())
GENERATED = {"build", "out", "release", "romfs", "translated", "__pycache__", ".ruff_cache"}
# Stable topic IDs correspond to the evidence sections of docs/MIMARI_HEDEFLER.md.
TOPICS = {
    "4.1": 'profile|prof_|rlog|asynclog|trace|framepace|sample|stats|census|timing|runtime_log|flash_work|slow.frame|histogram|memprobe',
    "4.2": 'serial|epoch|dirty|invalidat|sigof|changed|generation|shown|bitmap_written|stamp|\\.gen\\b|->gen\\b|_movedat|_insideat',
    "4.3": 'ahead|soon|request|queue|priority|pending|worker|cancel|embed_|preload|prefetch|async|loader|backing|unpack|file_read|packidle',
    "4.4": 'look_ahead|lookahead|placed|placement|timeline|nextframe|next_frame|_likely|clipdepth|clip_depth|halfgrid|filter_index|lookto',
    "4.5": 'alloc|memory|linear|vram|reclaim|c3d_tex|memalign|pool|malloc|heap|arena|free\\b|reserve|retire|recycl|reuse|releas|compact|occup|squeeze|evict|idle|onepage|pinning|fragment|holes|pressure',
    "4.6": 'texture|texinit|copy_pixels|copypixels|gpugen|upload|transfer|readback|canvas|cpustate|cpuepoch|sourcewritten|bitmapdata|gpuview|gpu_surface|texdelete|stage3d|tilejob|prepared',
    "4.7": 'budget|deadline|tick|period|rate|safe_point|thrott|refresh|lastgame|pace|prefetch|worker_claim|frame_time|clock|_frame|frameno|tsafe',
    "4.8": 'displayobject|outline|travers|hitbox|hittest|bounds|child|enterframe|underpoint|swfclip|_still|shape|reparent|sigof',
    "4.9": 'filter|surface|shadow|blur|mask|render|pass_|command|blend|gpucmd|scratch|composit|target|stencil|scissor|play_now',
    "4.10": 'as3_gc|gc_|sweep|marking|garbage|collect|barrier|root_|nursery|weak|finaliz|incremental|surviv|reclaim|_store_ptr',
    "4.11": 'emit|typed|speciali|bool_sites|as3dynsite|devirt|hoist|coerc|inference|stable_target|typecheck|codegen|push_rect|optimi|vector\\.<|generic|type_of|ast\\.',
}
COMMENTS = re.compile(r'''(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\\n])*')|(/\*[\s\S]*?\*/|//[^\n]*)''')
DECLARATIONS = {
    ".as": r"^[ \t]*(?:(?:public|private|static|internal|protected|final|override|native|dynamic|flash_proxy)\s+)*"
           r"(?:class|function|interface)\s+(?:(?:get|set)\s+)?([\w$]+)",
    ".c": r"^(?:[a-zA-Z_]\w*[ \t*]+)+([a-zA-Z_]\w*)[ \t]*\([^;{}]*?\)\s*\{",
    ".ps1": r"(?i)^[ \t]*function\s+([\w-]+)",
}


def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args]).decode("utf8")


def snapshot(root):
    """Read names from Git, bytes from disk. A tracked deletion must appear as removed."""
    def names(*args):
        return set(git(root, "ls-files", "-z", *args).split("\0")) - {""}

    head = git(root, "rev-parse", "HEAD").strip()
    tracked = names()
    added = names("--others", "--exclude-standard")
    ignored = names("--others", "-i", "--exclude-standard", "--", ".", ":!out", ":!build", ":!.ruff_cache")
    paths = {}
    for name in sorted(tracked | added | ignored):
        if name not in tracked and (GENERATED.intersection(Path(name).parts) or
                                    (name in ignored and group(name) in ("reference", "other"))):
            continue
        p = root / name
        if p.is_symlink() or not p.resolve().is_relative_to(root):
            raise ValueError(f"Unsafe path: {name}")
        if not p.exists() and name in tracked:
            continue
        if not p.is_file():
            raise ValueError(f"Expected an ordinary file: {name}")
        paths[name] = "tracked" if name in tracked else "untracked" if name in added else "ignored-source"
    return head, paths


def group(name):
    p = Path(name)
    if p.suffix.lower() not in SOURCE and p.name not in ("Makefile", "CMakeLists.txt"):
        return "reference" if p.suffix in (".expected", ".txt", ".md", ".json", ".xml", ".csv", ".rsf") else "other"
    if name.startswith("vendor/"):
        return "vendor"
    if "/tests/" in name or "/test_" in name or "/stage3d_diag/" in name:
        return "test/diagnostic"
    if name.startswith("tools/flixel_src/"):
        return "bundled-framework"
    if name.startswith(("flash/", "as3/", "platform/", "tools/as2c/lib/", "tools/as2c/lib_native/")):
        return "runtime/library"
    return "tool/build"


def index_file(name, text, symbols):
    """Collect declarations even in files with no hits. Preserve source line numbers."""
    ext = Path(name).suffix.lower()
    if ext == ".py":
        for node in ast.walk(ast.parse(text, filename=name)):
            if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                symbols.append((name, node.lineno, node.name, type(node).__name__))
        lines = text.split("\n")
        for tok in tokenize.generate_tokens(io.StringIO(text).readline):
            if tok.type == tokenize.COMMENT:
                row, col = tok.start
                lines[row - 1] = lines[row - 1][:col]
        return "\n".join(lines)
    if ext in (".c", ".h", ".inc", ".as", ".pica"):
        text = COMMENTS.sub(lambda m: "\n" * m[0].count("\n") if m[1] else m[0], text)
    pattern = DECLARATIONS.get(".c" if ext in (".h", ".inc") else ext)
    if pattern:
        breaks = [m.start() for m in re.finditer("\n", text)]
        for m in re.finditer(pattern, text, re.M):
            symbols.append((name, 1 + bisect_left(breaks, m.start(1)), m.group(1), "lexical"))
    return text


def digest(files):
    return hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest()


def previous(folder):
    """Accept the original inventory format, but never compare against a partial export."""
    info = json.loads((folder / "summary.json").read_text(encoding="utf8"))
    with (folder / "inventory.csv").open(encoding="utf-8-sig", newline="") as fp:
        entries = {r["file"]: r["sha256"] for r in csv.DictReader(fp, delimiter=";")
                   if r["group"] not in ("reference", "other")}
    if len(entries) != info["source_files"] or digest(entries) != info["source_sha256"]:
        raise ValueError("Incomplete baseline or source digest mismatch")
    return entries


def write_csv(path, fields, rows):
    with path.open("x", encoding="utf-8-sig", newline="") as fp:
        writer = csv.writer(fp, delimiter=";")
        writer.writerow(fields.split())
        writer.writerows(rows)


def run(root, out, baseline=None):
    root, out = root.resolve(), out.resolve()
    if out.is_relative_to(root):
        raise ValueError("Choose a new output directory outside the checkout")
    if out.exists():
        raise FileExistsError(out)
    before = previous(baseline) if baseline else None
    head, paths = snapshot(root)
    sources, inventory, symbols, hits = {}, [], [], []
    extensions, groups = Counter(), Counter()
    unmatched = total = 0
    patterns = {topic: re.compile(pattern) for topic, pattern in TOPICS.items()}
    for name, state in paths.items():
        data = (root / name).read_bytes()
        fingerprint = hashlib.sha256(data).hexdigest()
        kind, ext = group(name), Path(name).suffix.lower()
        count, tags = 0, []
        if kind not in ("reference", "other"):
            text = data.decode("utf-8-sig").replace("\r\n", "\n")
            count = len(text.splitlines())
            code = index_file(name, text, symbols).lower()
            breaks = [m.start() for m in re.finditer("\n", code)]
            for topic, rx in patterns.items():
                lines = sorted({1 + bisect_left(breaks, m.start()) for m in rx.finditer(code)})
                if lines:
                    tags.append(topic.split(".")[1])
                    for start in range(0, len(lines), 1000):
                        chunk = lines[start:start + 1000]
                        hits.append((name, kind, topic, len(chunk), ",".join(map(str, chunk))))
            unmatched += not tags
            total += count
            sources[name] = fingerprint
            groups[kind] += 1
            extensions[ext] += 1
        inventory.append((name, state, kind, ext, len(data), count, fingerprint, ",".join(tags)))

    if (head, paths) != snapshot(root) or any(
            hashlib.sha256((root / name).read_bytes()).hexdigest() != value for name, value in sources.items()):
        raise RuntimeError("Checkout changed during scan. Retry on a stable working tree.")
    out.mkdir(parents=True, exist_ok=False)
    write_csv(out / "inventory.csv", "file status group suffix bytes scanned_lines sha256 topic_numbers", inventory)
    write_csv(out / "matches.csv", "file group topic line_count candidate_lines", hits)
    write_csv(out / "symbols.csv", "file line name method", symbols)
    changed = None
    if before is not None:
        diff = [(n, before.get(n, ""), sources.get(n, "")) for n in sorted(before.keys() | sources.keys())
                if before.get(n) != sources.get(n)]
        write_csv(out / "changed.csv", "file previous_sha256 current_sha256", diff)
        changed = len(diff)
    info = {
        "commit": head, "symbol_rows": len(symbols), "tracked": list(paths.values()).count("tracked"),
        "files": len(paths), "source_files": len(sources), "lines": total, "python_ast": extensions[".py"],
        "extensions": dict(extensions), "groups": dict(groups), "no_keyword_match": unmatched,
        "source_sha256": digest(sources), "changed_sources": changed,
    }
    (out / "summary.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf8")
    return info


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, nargs="?", default=Path(__file__).resolve().parents[2])
    parser.add_argument("out", type=Path, nargs="?", help="New directory outside the checkout (default: system temp)")
    parser.add_argument("--baseline", type=Path, help="Earlier report with inventory.csv and summary.json")
    args = parser.parse_args(argv)
    root = args.root.resolve()
    if Path(git(root, "rev-parse", "--show-toplevel").strip()).resolve() != root:
        raise ValueError("Supply the repository root")
    stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S-%f")
    out = args.out or Path(tempfile.gettempdir()) / ("flashporter-scan-" + stamp)
    info = run(root, out, args.baseline)
    print(f"{info['source_files']} source files, {info['lines']} lines at {info['commit'][:12]}")
    print(f"Report: {out.resolve()}")
    if info["changed_sources"]:
        print(f"{info['changed_sources']} changed source files. Review changed.csv and affected callers.")
        return 2
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, SyntaxError, tokenize.TokenError, RuntimeError, subprocess.CalledProcessError) as e:
        sys.exit(f"Scan failed: {e}")
