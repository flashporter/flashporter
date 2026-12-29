# Architecture review inventory

From the FlashPorter root, run with Python 3.10+ and Git. The scanner uses the standard library and executes no scanned code.

```text
python -B tools/architecture_scan/scan.py
python -B tools/architecture_scan/scan.py . ../review-b --baseline ../review-a
python -B tools/tests/test_architecture_scan.py
```

The first command prints a fresh report path under the system temporary directory. To keep a baseline, give both positional arguments, for example `python -B tools/architecture_scan/scan.py . ../review-a`. Use a new directory outside the checkout for each report. The second command compares two working trees using the saved report. Original reports with a matching inventory digest are supported.

## Read the report

- `summary.json` gives HEAD and a digest of source paths and file contents, including local edits. A commit alone does not identify a dirty tree.
- `inventory.csv` lists present files and their content digests. Source lines include blanks. The group is a path-based classification.
- `matches.csv` lists candidate lines by topic in [architecture evidence sections 4.1–4.11](../../docs/MIMARI_HEDEFLER.md). Search the whole tree for alternative names as well. Strings and inactive branches may match.
- `symbols.csv` includes definitions even in files without topic hits. Python uses the AST. C, ActionScript and PowerShell use approximate patterns. Macros and unusual syntax can escape detection.
- `changed.csv` appears only with a baseline. An empty previous or current digest marks an addition or removal. Follow changed implementations into their callers, tests and build rules. Look up documentation and trial history separately.

CSV uses UTF-8 with BOM and semicolons. Exit 0 means the scan completed and no supplied baseline differed. Exit 2 **with a completed summary and differences** means review the changed sources. Argument errors can also exit 2. Treat any incomplete report as a failure. Use a stable tree and retry if a concurrent edit invalidates the scan.

## Scope and decisions

The inventory includes tracked files present on disk, non-ignored additions and ignored sources outside generated directories. See `SOURCE`, `GENERATED` and `group` for selection. Removed sources appear through baseline comparison. It excludes sibling game repositories. Source must decode as UTF-8. Symlinks and non-file entries fail closed. Keep reports local. They contain file paths and identifiers.

For each proposal follow [AGENTS.md](../../AGENTS.md) and [the trial record](../../audit/DENENENLER.md). Trace the real path from the caller through conditional branches to tests. A match may belong only to a diagnostic build, a test, a bundled library or another backend. No match is inconclusive. Record the remaining cross-system gap, the changed decision and a falsifiable acceptance test. A source comparison does not test behavior, measure speed or certify visual parity.

The [focused tests](../tests/test_architecture_scan.py) run in the existing Python test discovery job. The scanner itself is a manual review tool. It never starts an engine build or an emulator.
