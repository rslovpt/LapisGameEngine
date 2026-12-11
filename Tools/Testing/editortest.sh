#!/usr/bin/env bash
# Automated editor test on Linux: lays out a Windows-like install
# (Binaries/, Projects/, Templates/), opens LapisEditor in a real X11 window
# (1280x800, UI scale 1) and clicks through the redesigned UI with
# synthesized mouse/keyboard input:
#   FILE > New Project (First Person template) > Create, select in Explorer,
#   drag a number in Properties, Play / Stop, command bar, FILE > Export Game.
#   Tools/Testing/editortest.sh <build/bin dir> <output dir>
set -u
BIN=$(cd "${1:-build/bin}" && pwd)
OUT=${2:-/tmp/lapis_editortest}
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$ROOT/Tools/Testing"
rm -rf "$OUT"; mkdir -p "$OUT/install/Binaries"
cp "$BIN"/LapisEditor "$BIN"/LapisPlayer "$OUT/install/Binaries/"
cp -r "$ROOT/Projects" "$ROOT/Templates" "$OUT/install/"
INSTALL="$OUT/install"

Xvfb :96 -screen 0 1280x800x24 -nolisten tcp >/dev/null 2>&1 &
XVFB=$!
trap 'kill $XVFB 2>/dev/null' EXIT
export DISPLAY=:96 LAPIS_NO_SHELL_OPEN=1
sleep 1
"$INSTALL/Binaries/LapisEditor" --width 1280 --height 800 > "$OUT/editor.log" 2>&1 &
ED=$!
for i in $(seq 1 60); do grep -q "Editor: opened project" "$OUT/editor.log" 2>/dev/null && break; sleep 0.5; done
sleep 2
X="python3 $HERE/xinput.py"
shot() { import -window root "$OUT/$1.png" 2>/dev/null; }

shot 01_editor
# File > New Project...  (menu rows, 24 units each: PROJECT heading, New Project...)
$X move 60 15 , click 1 , sleep 0.6
shot 02_file_menu
$X move 100 69 , click 1 , sleep 0.8
# Name field (modal 640x470 centered -> fields under the template cards)
$X move 600 382 , click 1 , sleep 0.2 , combo Control a , type TestGame , sleep 0.3
shot 03_new_project_dialog
$X move 889 604 , click 1 , sleep 3
shot 04_project_created
# Outliner: first actor under the level row
$X move 1050 221 , click 1 , sleep 0.8
shot 05_selected_properties
# Details: drag Location X to the right
$X move 1107 520 , drag 1 80 0 0.6 , sleep 0.6
shot 06_dragged_position
# Save the level (Ctrl+S) - the bottom bar switches back to "All Saved"
$X move 700 400 , down Control , tap s , up Control , sleep 0.8
# Play / Stop
$X tap F5 , sleep 3 , key W 1.0 , sleep 1
shot 07_playing
$X tap Escape , sleep 0.5 , tap Escape , sleep 1.5
shot 08_stopped
# Console command field (bottom bar)
$X move 450 786 , click 1 , sleep 0.3 , type 'print("hello from command")' , tap Enter , sleep 0.8
shot 09_command
# File > Export Game...
$X move 60 15 , click 1 , sleep 0.6 , move 100 357 , click 1 , sleep 1
shot 10_export_dialog
$X move 919 689 , click 1 , sleep 5
shot 11_exported
$X tap Enter , sleep 0.5
kill $ED 2>/dev/null; wait $ED 2>/dev/null

LOG="$OUT/editor.log"; sed -i 's/\x1b\[[0-9;]*m//g' "$LOG"
fail=0
check() { if grep -q "$1" "$LOG"; then echo "PASS: $2"; else echo "FAIL: $2"; fail=1; fi; }
check "opened project 'Sandbox'"      "editor opens the last/default project"
check "Created project 'TestGame'"    "FILE > New Project creates a project from a template"
check "opened project 'TestGame'"     "the new project is opened"
check "Saved Scenes/"                 "the level was saved"
check "Editor: Play"                  "F5 starts play mode"
check "Editor: Stop"                  "Esc stops play mode"
check "hello from command"            "the command bar runs Luau"
check "Packaged 'TestGame'"           "FILE > Export Game packages the game"
[ -x "$INSTALL/Export/TestGame/TestGame" ] && echo "PASS: exported executable exists" || { echo "FAIL: exported executable missing"; fail=1; }
grep -q "^Name=TestGame" "$INSTALL/Export/TestGame/Content/project.lapis" 2>/dev/null && echo "PASS: exported project carries the game name" || { echo "FAIL: exported project.lapis"; fail=1; }
if grep -E "\[(ERROR|FATAL)\]" "$LOG"; then echo "FAIL: errors in log"; fail=1; else echo "PASS: no errors in log"; fi
echo "Screenshots: $OUT"
exit $fail
