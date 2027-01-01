"""A game's folder as a repository of its own: what FlashPorter writes there, and whether it is still as it was written.

  python tools/port.py --game ../<name> sync       (in flashporter) after gen + assets: engine/, the repository's own files
                                                   and flashporter.lock
  python tools/port.py --game ../<name> verify     (also in the game: python engine/tools/port.py verify) FAILS when a file
                                                   of engine/, generated/ or assets/ is not the one the lock names

These belong to FlashPorter and are written again by the next sync, so nothing is changed in them by hand:
  engine/            the runtime (as3, flash, platform, vendor) and the tools that build the game; not the translator
  generated/         the game's C (port.py gen)
  assets/            the converted pictures, sounds and data (port.py assets)
  flashporter.lock   the FlashPorter version and the SHA-256 of these three folders
  .github/workflows/build-3dsx.yml, .github/ISSUE_TEMPLATE/bug_report.yml, .gitignore, .gitattributes, AGENTS.md,
  CLAUDE.md   (tools/game_repo/)
README.md and BUILD.cmd are written once, when there is none. Everything else (original/, port/, home/, tests/, port.json) is the game's.
"""
import hashlib
import json
import shutil
import subprocess
from pathlib import Path

LOCK = "flashporter.lock"
OWNED = ("engine", "generated", "assets")
ENGINE_DIRS = ("as3", "flash", "platform", "vendor")
ENGINE_TOOLS = ("port.py", "port_hooks_gen.py", "port_layers.py", "argb_squares.py", "port_override.py", "braces.py", "plays.py", "foresee.py", "avm1/swf.py", "avm1/bytecode.py", "game_sync.py", "game_schema.py", "controls_report.py", "build_log.py", "one_run.py", "scanned_globals.py", "api_registry/flash_api.json", "home/cia.py", "home/cia.rsf", "home/home_art.py",
                "home/icon.png", "azahar/azahar_shot.ps1",
                "flixel_src/2.55/org/flixel/data/nokiafc22.ttf")
TEXT = (".c", ".h", ".inc", ".py", ".rsf", ".ps1", ".md", ".html")
# in tools/game_repo/ -> in the game
REPO_FILES = {"gitignore": ".gitignore", "gitattributes": ".gitattributes", "BUILD.cmd": "BUILD.cmd",
              "workflows/build-3dsx.yml": ".github/workflows/build-3dsx.yml",
              # 2026-12-16: the players' bug form asks for the recorded play (platform/3ds/plays.h), as Super Mario 63 3DS's asks
              # for the build and the console
              "ISSUE_TEMPLATE/bug_report.yml": ".github/ISSUE_TEMPLATE/bug_report.yml",
              "AGENTS.md": "AGENTS.md", "CLAUDE.md": "CLAUDE.md"}  # 2026-12-10: the rules for AI agents in the game
# files an older FlashPorter wrote: sync removes them while they still start with its line
OLD_REPO_FILES = (".github/workflows/build-cia.yml",)  # 2026-12-05: build-3dsx.yml makes the .cia too
WRITTEN_BY = b"# written by FlashPorter"


def files_of(folder):
    """every file of it that belongs in the repository, in a fixed order"""
    found = [f for f in Path(folder).rglob("*") if f.is_file() and "__pycache__" not in f.parts and f.suffix != ".pyc"
             and f.relative_to(folder).parts[0] not in ("build", "out")]
    return sorted(found, key=lambda f: f.relative_to(folder).as_posix())


def tree_hash(folder):
    """the SHA-256 of all names and contents"""
    h = hashlib.sha256()
    for f in files_of(folder):
        h.update(f.relative_to(folder).as_posix().encode("utf-8") + b"\0" + hashlib.sha256(f.read_bytes()).digest())
    return h.hexdigest()


def put(dst, data):
    """-> True when the file changed (one that is the same keeps its time: it is not compiled again)"""
    if dst.exists() and dst.read_bytes() == data:
        return False
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(data)
    return True


def engine_files(eng):
    """path in engine/ -> its bytes. Text has LF line ends in every checkout of FlashPorter"""
    eng = Path(eng)
    src = [f for d in ENGINE_DIRS for f in files_of(eng / d)] + [eng / "tools" / t for t in ENGINE_TOOLS]
    out = {}
    for f in src:
        data = f.read_bytes()
        out[f.relative_to(eng).as_posix()] = data.replace(b"\r\n", b"\n") if f.suffix in TEXT else data
    return out


def version(eng):
    """(commit, True when files that are not committed went in too)"""
    def git(*a):
        r = subprocess.run(["git", "-C", str(eng), *a], capture_output=True, text=True, errors="replace")
        return r.stdout.strip() if r.returncode == 0 else None
    try:
        commit = git("rev-parse", "HEAD")
        return commit or "", bool(commit is None or git("status", "--porcelain"))
    except OSError:
        return "", True


def data_folder(cfg, name):
    """the game's folder on the SD card as a player sees it (port.py DATA_ROOT: port.json "data_root")"""
    root = cfg.get("data_root", "sdmc:/3ds/" + name)
    return "SD:" + root[len("sdmc:"):] if root.startswith("sdmc:") else root


def readme(cfg, name, title, programs):
    by = cfg.get("author", "").split(" / ")[0]
    text = ["# %s" % title, "", "**%s**%s on the Nintendo 3DS. The game's own ActionScript, translated to C with "
            "[FlashPorter](https://github.com/flashporter/flashporter)." % (title, " by " + by if by else ""), "",
            "## Play", "", "Copy `%s.3dsx` to `SD:/3ds/` and start it from the Homebrew Launcher, or install `%s.cia` with FBI and start it "
            "from the HOME menu (the release page has a QR code for FBI's Remote Install). Saves go to `SD:/3ds/%s/`."
            % (name, name, name), "", "START + SELECT leaves the game.", "",
            "## Build", "", "```", "python engine/tools/port.py build        release/%s.3dsx" % name,
            "python engine/tools/port.py cia          release/%s.cia (needs makerom and bannertool)" % name, "```", "",
            "Needs devkitPro (3ds-dev), Python 3.10 or newer and Pillow.", "",
            "`engine/`, `generated/`, `assets/` and `flashporter.lock` are written by FlashPorter: changes made there by hand are lost. "
            "The game's own files are `original/` (its source), `port/` (functions replaced on the 3DS), `home/` (icon and banner), "
            "`tests/` and `port.json`.", "",
            "## Own code", "",
            "`port/` holds what the 3DS needs beyond the translated game (the lower screen, 3D depth, touch menus, a menu that has no "
            "sense without a mouse): whole generated functions replaced, in `port/common`, `port/3ds` or `port/pc`, and `port/assets` "
            "for a replaced picture or data file. The [porting guide](https://github.com/flashporter/flashporter/blob/main/docs/PORTING_GUIDE.md#71-replacing-a-generated-function-for-one-game-port-overrides) "
            "explains the format and the `as2c-base` hash.", "", "## Source", "", "Original game: %s" % (cfg.get("original_repo") or "see original/") + ".", "",
            "On a console without `SD:/3ds/dspfirm.cdc` the sound is played by [OpenDSP](https://github.com/Cellenseres/OpenDSP) "
            "(Cellenseres, BSD 2-Clause: `engine/vendor/opendsp/LICENSE`)."]
    if not programs:
        text += ["", "No license came with the original game: the rights are its authors'."]
    return "\n".join(text) + "\n"


def sync(game, eng, name, title, cfg):
    """engine/, the repository's files and the lock. -> a line that says what changed"""
    game, eng = Path(game), Path(eng)
    for need in ("generated/game/gen", "assets"):
        if not (game / need).is_dir():
            raise ValueError("%s is missing: run gen and assets first (or check)" % (game / need))
    new = engine_files(eng)
    changed = sum(put(game / "engine" / rel, data) for rel, data in new.items())
    gone = [f for f in files_of(game / "engine") if f.relative_to(game / "engine").as_posix() not in new]
    for f in gone:
        f.unlink()
    for src, dst in REPO_FILES.items():
        data = (eng / "tools/game_repo" / src).read_bytes().replace(b"\r\n", b"\n").replace(b"@NAME@", name.encode()).replace(b"@TITLE@", title.encode("utf-8"))
        data = data.replace(b"@DATA@", data_folder(cfg, name).encode("utf-8"))
        if dst != "BUILD.cmd":
            put(game / dst, data)
        elif not (game / dst).exists():  # (a game's own BUILD.cmd is kept)
            put(game / dst, data.replace(b"\n", b"\r\n"))
    for old in OLD_REPO_FILES:
        if (game / old).is_file() and (game / old).read_bytes().startswith(WRITTEN_BY):
            (game / old).unlink()
    if not (game / "README.md").exists():
        lic = any(f.is_file() for pat in ("LICEN*", "licen*", "original/LICEN*", "original/licen*") for f in game.glob(pat))
        put(game / "README.md", readme(cfg, name, title, lic).encode("utf-8"))
    commit, dirty = version(eng)
    lock = {"flashporter": commit, "uncommitted_changes": dirty, **{d: tree_hash(game / d) for d in OWNED}}
    put(game / LOCK, (json.dumps(lock, indent=2) + "\n").encode())
    return "%d engine files changed, %d removed; FlashPorter %s%s" % (changed, len(gone), commit[:12] or "(no git)", " + uncommitted changes" if dirty else "")


def written_paths():
    """what sync writes in a game (relative paths): the only files publish commits"""
    return [*OWNED, LOCK, *(d for d in REPO_FILES.values() if d != "BUILD.cmd"), *OLD_REPO_FILES]


def publish(game, eng, push=True):
    """commit what sync wrote in the game's repository (and push it). -> a line that says what was done.
    Refuses when the lock does not name FlashPorter's current commit: a game would point at a version nobody can find.
    The game's own files (port/, home/, README.md, ...) are never committed here: they are only named."""
    game, eng = Path(game), Path(eng)

    def git(*a, check=True, strip=True):
        r = subprocess.run(["git", "-C", str(game), *a], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if check and r.returncode != 0:
            raise ValueError("git %s: %s" % (" ".join(a), (r.stderr or r.stdout).strip()[-400:]))
        return r.stdout.strip() if strip else r.stdout

    if not (game / ".git").exists():
        raise ValueError("%s is not a git repository" % game)
    bad = verify(game)
    if bad:
        raise ValueError("\n  ".join(bad))
    lock = json.loads((game / LOCK).read_text(encoding="utf-8"))
    commit, dirty = version(eng)
    if dirty or lock.get("uncommitted_changes"):
        raise ValueError("FlashPorter has changes that are not committed (or had them at the last sync): commit FlashPorter, then sync")
    if lock.get("flashporter") != commit:
        raise ValueError("flashporter.lock names %s, FlashPorter is at %s: sync first" % (str(lock.get("flashporter"))[:12], commit[:12]))
    paths = [p for p in written_paths() if (game / p).exists() or git("ls-files", "--", p)]
    git("add", "-A", "--", *paths)
    staged = git("diff", "--cached", "--name-only", "--", *paths)
    # -z: names as they are (no quotes around a name with a space)
    changed = [e[3:] for e in git("status", "--porcelain", "-z", "--no-renames", strip=False).split("\0") if len(e) > 3]
    others = [n for n in changed if not any(n == p or n.startswith(p + "/") for p in written_paths())]
    did = []
    if staged:
        # only FlashPorter's paths: something the user staged by hand in the game's own files stays out of this commit
        git("commit", "-q", "-m", "FlashPorter %s" % commit[:12], "--", *paths)
        did.append("committed %d files" % len(staged.splitlines()))
    else:
        did.append("nothing to commit")
    if push:
        if not git("rev-parse", "--abbrev-ref", "@{u}", check=False):
            raise ValueError("the branch has no upstream: git -C %s push -u origin HEAD" % game)
        if int(git("rev-list", "--count", "@{u}..HEAD") or 0):
            git("push", "-q")
            did.append("pushed")
        else:
            did.append("remote is up to date")
    if others:
        did.append("the game's own changes left alone: %s" % ", ".join(others[:5]) + (" ..." if len(others) > 5 else ""))
    return "; ".join(did)


def verify(game):
    """-> list of problems"""
    game = Path(game)
    if not (game / LOCK).exists():
        return ["%s is missing: run sync in FlashPorter" % LOCK]
    lock = json.loads((game / LOCK).read_text(encoding="utf-8"))
    return ["%s/ is not what FlashPorter wrote (flashporter.lock): a file there was changed, added or lost. Change port/ or FlashPorter "
            "instead, then sync" % d for d in OWNED if not (game / d).is_dir() or tree_hash(game / d) != lock.get(d)]
