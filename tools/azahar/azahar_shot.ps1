# Runs the game's .3dsx (already copied to the Azahar SD folder by "port.py deploy") in the
# Azahar emulator with an autotest script, waits, captures the Azahar window and quits.
# Called by:  python tools/port.py azahar --wait 20 --script tests/play.txt --out shot.png
#
# autotest.txt lines: see platform/common/script.h ("freeze N", "seed S", "slider V",
# "<frame> btn A down", "<frame> touch X Y", ...).
# The script temporarily switches Azahar to the plain top/bottom layout and restores
# qt-config.ini afterwards. autotest.txt is deleted at the end so normal play is unaffected.
# Another Azahar that is open stays open: this run gets a window of its own beside it and closes only that one. Only the
# same game open in another window stops the script (the two would write the same saves, autotest.txt and runtime.log).
# -Wait is the LONGEST wait. With -DoneText the script stops as soon as runtime.log contains that
# text (e.g. "CRAWL FINISHED"); with -StallSeconds N it stops when runtime.log has not grown for N
# seconds (the game hung or crashed). Tests then take as long as the game needs, not the worst case.
param(
	[string]$Script = "",
	[string]$ScriptFile = "",
	[int]$Freeze = 0,
	[int]$Wait = 45,
	[switch]$Stereo, # side-by-side stereoscopic top screen (render_3d=1, 3D slider = factor_3d): both eyes in the shot
	[string]$Out = "azahar_shot.png",
	[string]$Product = "game",   # base name of the .3dsx installed in sdmc/3ds (port.json "name")
	[string]$Program = "",                    # start this file (a .cxi: port.py azahar --cxi) and not the .3dsx
	[string]$DataDir = "",                    # sdmc/3ds/<DataDir> holds saves/log/autotest.txt (default = Product)
	[string]$Azahar = "",                     # path of azahar.exe (port.json "azahar_exe"); empty = search PATH, Downloads (2126.2), then Program Files/LOCALAPPDATA
	[string]$DoneText = "",                   # stop early when runtime.log contains this text
	[int]$StallSeconds = 0,                   # stop early when runtime.log has not grown for this many seconds (0 = off)
	[switch]$GdbStub,                         # Azahar's GDB server on (port 24689): the emulator waits for a debugger to
	                                          # connect before it runs (tools/azahar/azahar_profile.py samples the game with it)
	[string]$SdRoot = "",                     # the Azahar SD folder (port.json "azahar_sdmc"); empty = %APPDATA%\Azahar\sdmc
	[switch]$Unthrottled                      # no speed limit (frame_limit=0, no vsync): the emulator runs as fast as
	                                          # the PC can. Time measured by the game itself (svcGetSystemTick: the
	                                          # emulated console clock) stays right; only the wall-clock time shrinks.
)
$ErrorActionPreference = "Stop"
if ($Azahar -eq "") {
	$cmd = Get-Command azahar.exe -ErrorAction SilentlyContinue
	if ($cmd) { $Azahar = $cmd.Source }
	else {
		# Prefer Downloads (2126.2): Azahar 2127.1 has OpenGL stereo left-eye freeze and Vulkan ErrorDeviceLost regressions on several Flixel demos.
		$found = Get-ChildItem "$env:USERPROFILE\Downloads" -Recurse -Depth 2 -Filter azahar.exe -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
		if ($found) { $Azahar = $found.FullName }
		if (-not $Azahar) {
			$candidates = @(
				"$env:ProgramFiles\Azahar\azahar.exe",
				"${env:ProgramFiles(x86)}\Azahar\azahar.exe",
				"$env:LOCALAPPDATA\Programs\Azahar\azahar.exe",
				"$env:LOCALAPPDATA\Azahar\azahar.exe"
			)
			$Azahar = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
		}
	}
}
if (-not (Test-Path $Azahar)) { throw "azahar.exe not found: pass -Azahar <path> or set azahar_exe in port.json" }
if ($DataDir -eq "") { $DataDir = $Product }
if ($SdRoot -eq "") { $SdRoot = "$env:APPDATA\Azahar\sdmc" }
# deploy, the .3dsx started here, autotest.txt and the saves all on the same SD folder (audit DER-10)
$data = "$SdRoot\3ds\$DataDir"
$game = "$SdRoot\3ds\$Product.3dsx"
if ($Program -ne "") { $game = $Program }
if (-not (Test-Path $game)) { throw "$game is missing: run  port.py deploy  (or  cia --cxi)" }
New-Item -ItemType Directory -Force $data | Out-Null   # the game creates it on its first run; the script may come first
$cfg = "$env:APPDATA\Azahar\config\qt-config.ini"
$bak = "$env:TEMP\${Product}_qt-config.ini.bak"

$text = $Script
if ($Freeze -gt 0) { $text = "freeze $Freeze`n" + $text }
if ($ScriptFile -ne "") { $text = $text + "`n" + (Get-Content $ScriptFile -Raw) }
# autotest.txt is written only after the checks below and removed in the finally block: a leftover file would put
# the game into frozen autotest mode on its next normal start.

# Another Azahar window (a person's, another piece of work) is left alone: this run opens its own (the user, 2026-12-22).
$mine = @(Get-CimInstance Win32_Process -Filter "Name='azahar.exe'" | Where-Object { $_.CommandLine -like "*$Product.3dsx*" })
# the same game in an emulator this script did not start (a person playing it) is not ours either: it was
# stopped before (audit DER-07, 2026-11-25). This script stops only the process it starts ($proc).
if ($mine.Count -gt 0) { throw "This game is already running in Azahar (pid $($mine[0].ProcessId)), not started by this run: not touching it. Close it, then retry." }
Copy-Item $cfg $bak -Force
# The debugger's door is only ever opened by a run with -GdbStub. One that was stopped before it put the settings back left it open, every
# later backup had it so, and the player's own Azahar opened with it (2026-12-25): what is put back has it shut.
(Get-Content $bak) -replace '^use_gdbstub\\default=false$', 'use_gdbstub\default=true' -replace '^use_gdbstub=true$', 'use_gdbstub=false' | Set-Content $bak -Encoding utf8
# an autotest.txt that was there before is put back afterwards (audit DER-08); one this run wrote is removed
$autotest = "$data\autotest.txt"
$autotestBak = $null
if (Test-Path $autotest) { $autotestBak = "$env:TEMP\${Product}_autotest.txt.bak"; Copy-Item $autotest $autotestBak -Force }
$done = $false
$cfgBack = $false
try {
	Set-Content $autotest $text -Encoding ascii
	$mode3d = if ($Stereo) { 'render_3d=1' } else { 'render_3d=0' }
	$lines = (Get-Content $bak) -replace '^render_3d=\d$', $mode3d -replace '^layout_option=4$', 'layout_option=0'
	if ($Stereo) { $lines = $lines -replace '^render_3d\\default=true$', 'render_3d\default=false' }
	if ((Get-Content $bak -Raw) -match '(?m)^layout_option=4$') { $lines = $lines -replace '^layout_option\\default=true$', 'layout_option\default=false' }
	if ($Unthrottled) {
		$lines = $lines -replace '^frame_limit\\default=true$', 'frame_limit\default=false' -replace '^frame_limit=\d+$', 'frame_limit=0' `
			-replace '^use_vsync\\default=true$', 'use_vsync\default=false' -replace '^use_vsync=true$', 'use_vsync=false'
	}
	if ($GdbStub) {
		$lines = $lines -replace '^use_gdbstub\\default=true$', 'use_gdbstub\default=false' -replace '^use_gdbstub=false$', 'use_gdbstub=true'
	}
	$lines | Set-Content $cfg -Encoding utf8
	# the previous run's log must not answer -DoneText / -StallSeconds of this run: before this,
	# a run after a finished one stopped within a second ("FROZEN at frame" was still in the old log)
	# (it is put away, not deleted: port.py keep_logs has moved it already when this script was started by it)
	if (Test-Path "$data\runtime.log") {
		New-Item -ItemType Directory -Force "$data\logs" | Out-Null
		$n = [int](1 + (Get-ChildItem "$data\logs" | ForEach-Object { if ($_.Name -match '^\d+') { [int]$Matches[0] } } | Measure-Object -Maximum).Maximum) # (Measure-Object gives a double, which {0:d4} refuses)
		Move-Item "$data\runtime.log" ("$data\logs\{0:d4}_runtime.log" -f $n)
	}
	$proc = Start-Process $Azahar -ArgumentList "`"$game`"" -PassThru
	# the settings go back as soon as this Azahar has read them: another one opened or closed meanwhile has its own
	$opened = Get-Date
	while (-not $proc.HasExited -and $proc.MainWindowHandle -eq 0 -and ((Get-Date) - $opened).TotalSeconds -lt 15) { Start-Sleep -Milliseconds 250; $proc.Refresh() }
	Start-Sleep 3
	Copy-Item $bak $cfg -Force
	$cfgBack = $true
	if ($DoneText -eq "" -and $StallSeconds -le 0) {
		Start-Sleep $Wait
	} else {
		# poll runtime.log (opened shared: the game is writing it)
		$log = "$data\runtime.log"
		$start = Get-Date; $lastSize = -1; $lastGrow = $start
		while (((Get-Date) - $start).TotalSeconds -lt $Wait -and -not $proc.HasExited) {
			Start-Sleep -Milliseconds 500
			if (-not (Test-Path $log)) {
				if ($StallSeconds -gt 0 -and ((Get-Date) - $lastGrow).TotalSeconds -ge $StallSeconds) { break }
				continue
			}
			try {
				$fs = [System.IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
				$size = $fs.Length
				$text = ""
				if ($DoneText -ne "") { $text = (New-Object System.IO.StreamReader($fs)).ReadToEnd() }
				$fs.Close()
			} catch { continue }
			if ($DoneText -ne "" -and $text.Contains($DoneText)) { $done = $true; Start-Sleep 1; break }
			if ($size -ne $lastSize) { $lastSize = $size; $lastGrow = Get-Date }
			elseif ($StallSeconds -gt 0 -and ((Get-Date) - $lastGrow).TotalSeconds -ge $StallSeconds) { break }
		}
	}
	Add-Type -AssemblyName System.Drawing
	Add-Type @'
using System; using System.Runtime.InteropServices;
public class AzWin {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  public struct RECT { public int L, T, R, B; } }
'@
	if (-not $proc.HasExited) {
		$p = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
		if ($p -and $p.MainWindowHandle -ne 0) {
			$r = New-Object AzWin+RECT
			[AzWin]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
			$bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
			$g = [System.Drawing.Graphics]::FromImage($bmp)
			$hdc = $g.GetHdc(); [AzWin]::PrintWindow($p.MainWindowHandle, $hdc, 2) | Out-Null; $g.ReleaseHdc($hdc)
			$bmp.Save($Out)
		}
	}
} finally {
	if ($proc) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
	Start-Sleep 1
	if (-not $cfgBack) { Copy-Item $bak $cfg -Force }
	if ($autotestBak) { Move-Item $autotestBak $autotest -Force }
	else { Remove-Item $autotest -ErrorAction SilentlyContinue }
}
Get-Content "$data\runtime.log" -ErrorAction SilentlyContinue
"saved $Out"
if ($DoneText -ne "" -and -not $done) {
	# a timeout or a hang is not the frame that was asked for: its picture must not be compared (audit DER-06)
	Write-Error "runtime.log never showed '$DoneText' (timeout, hang or crash): the screens are not of that frame" -ErrorAction Continue
	exit 3
}
