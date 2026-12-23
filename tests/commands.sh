#!/usr/bin/env bash
# Exercise the real Linux commands without touching the caller's installation.
set -euo pipefail
root=$(dirname -- "$(dirname -- "$(realpath -- "$0")")")
sandbox=$(mktemp -d)
trap 'rm -r -- "$sandbox"' EXIT
export HOME="$sandbox/Home with spaces" XDG_DATA_HOME="$sandbox/user data"
export SHELL=/bin/bash QT_QPA_PLATFORM=offscreen
mkdir -p "$HOME"
cd "$sandbox"

"$root/notes" build
test ! -e "$HOME/.local/bin/notes-app"
"$root/notes" install
# Simulate a fresh terminal and make sure the installed commands work outside
# the checkout, with or without an existing user PATH entry.
source "$HOME/.bashrc"
test "$(command -v notes)" = "$HOME/.local/bin/notes"
test "$(command -v notes-app)" = "$HOME/.local/bin/notes-app"
notes-app --build-info | grep -F 'Vesper rolling'
notes build
notes install
notes-app --build-info
test "$(grep -cx '# Vesper commands' "$HOME/.bashrc")" = 1
desktop="$XDG_DATA_HOME/applications/vesper.desktop"
grep -Fx "Exec=\"$HOME/.local/bin/notes-app\" %f" "$desktop"
if command -v desktop-file-validate >/dev/null; then
    desktop-file-validate "$desktop"
fi
if notes install unexpected || notes invalid; then
    echo 'The dispatcher accepted an invalid command.' >&2
    exit 1
fi

# An existing unrelated command must survive a failed installation.
unlink "$HOME/.local/bin/notes-app"
echo unrelated > "$HOME/.local/bin/notes-app"
if "$root/packaging/install-linux.sh"; then
    echo 'The installer overwrote a conflicting command.' >&2
    exit 1
fi
grep -Fx unrelated "$HOME/.local/bin/notes-app"
