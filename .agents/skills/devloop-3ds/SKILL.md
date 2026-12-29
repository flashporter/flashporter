---
name: devloop-3ds
description: Build and run FlashPorter 3DS games on a real Nintendo 3DS over Wi-Fi using FlashPorter's integrated Dev Loop tools (tools/devloop.py and tools/devloop_run.py). Use when verifying real-hardware FPS, PICA200 rendering, 3D stereo, memory, screenshots, or crashes on a real 3DS.
---

# FlashPorter Real-3DS Dev Loop

FlashPorter integrates KClough's `devloop-3ds` receiver workflow directly into the repo:
- `tools/devloop.py`: low-level Wi-Fi CLI (`pair`, `ping`, `put`, `get`, `rm`, `run`, `play`, `allow`, `install`).
- `tools/devloop_run.py`: builds a fast `-DDEVLOOP` test `.3dsx` (recompiling only `platform/flash/main_3ds.c` into `build/translated/3ds/<name>-devloop.3dsx` without ever touching `release/<name>.3dsx`), sends it to `/3ds/<name>-devloop.3dsx`, runs an `autotest.txt` or manual session, returns automatically to `/3ds/devloop.3dsx`, fetches `runtime.log`, `stderr.txt`, `screen_top.bmp`, `screen_bottom.bmp` (and `crash.txt`), and runs `arm-none-eabi-addr2line` on any crash.
- `platform/3ds/devloop_return.h` & `platform/3ds/devloop_watchdog.h`: wired into `platform/flash/main_3ds.c` behind `#ifdef DEVLOOP` (auto-return on exit, auto-exit after `freeze N`, and crash/freeze reboot watchdog).

## Before touching the console

1. Run `python tools/devloop.py ping` from the `flashporter` root.
   - If it prints `the receiver is up, Wi-Fi X/3`, the 3DS is ready.
   - If it says `not paired yet`, ask the user for the IP and pairing code shown on the 3DS screen, then run `python tools/devloop.py pair <ip> <code>`. Never commit or log the IP/code.
   - If connection is refused / timed out, ask the user to open **Dev Loop** (`/3ds/devloop.3dsx`) from the Homebrew Launcher.
2. Never run two `devloop` commands concurrently (only one app runs on the 3DS at a time).

## Running a FlashPorter game on real 3DS

```powershell
# Automated scripted run (auto-generates freeze 180 autotest.txt, pulls logs & BMPs):
python tools/devloop_run.py --game ../<name> --frames 180 --wait 240 --clean-remote

# Custom movement/input script (platform/common/script.h format: stick, btn, touch, freeze):
python tools/devloop_run.py --game ../<name> --script path/to/script.txt --wait 240 --clean-remote

# Manual interactive session (user plays and exits with SELECT+START -> returns to Dev Loop):
python tools/devloop_run.py --game ../<name> --manual --clean-remote
```

Outputs land in `../<name>/build/translated/devloop/` (or `--out DIR`). Convert `screen_top.bmp` / `screen_bottom.bmp` to PNG with Pillow if your image viewer requires PNG.

## Handling freezes, crashes, and rules

- If `play` prints `FROZE`, `CRASHED`, or `not back after ...`: **do not blindly retry**. Ask the user to check the 3DS screen and reopen Dev Loop, then fetch `/3ds/devloop.froze`, `/3ds/<data>/runtime.log`, and `/3ds/<data>/crash.txt`, decode `pc`/`lr` with `arm-none-eabi-addr2line -fe ../<name>/build/translated/3ds/<name>-devloop.elf <pc> <lr>`, remove `/3ds/devloop.froze` and any leftover `/3ds/<data>/autotest.txt`, and fix the root cause first.
- Never put `-DDEVLOOP` in `release/<name>.3dsx` builds.
- Never touch or delete `/3ds/devloop.3dsx`, `/3ds/devloop.key`, or `/3ds/devloop.ids`.
- Only claim real-3DS results when actually measured via Dev Loop or user hardware logs (never call Azahar "3DS").
