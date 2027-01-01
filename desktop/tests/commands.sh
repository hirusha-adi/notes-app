#!/usr/bin/env bash
# Exercise the real Linux commands without touching the caller's installation.
set -euo pipefail
root=$(dirname -- "$(dirname -- "$(realpath -- "$0")")")
checkout=$(dirname -- "$root")
sandbox=$(mktemp -d)
trap 'rm -r -- "$sandbox"' EXIT
export HOME="$sandbox/Home with spaces" XDG_DATA_HOME="$sandbox/user data"
export SHELL=/bin/bash QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME="$sandbox/config"
mkdir -p "$HOME"
cd "$sandbox"

"$checkout/notes" build
test ! -e "$HOME/.local/bin/notes-app"
"$checkout/notes" install
cmp "$checkout/README.md" "$XDG_DATA_HOME/vesper/README.md"
diff -r "$checkout/docs" "$XDG_DATA_HOME/vesper/docs"
# Simulate a fresh terminal and make sure the installed commands work outside
# the checkout, with or without an existing user PATH entry.
source "$HOME/.bashrc"
test "$(command -v notes)" = "$HOME/.local/bin/notes"
test "$(command -v notes-app)" = "$HOME/.local/bin/notes-app"
(
    unset DISPLAY WAYLAND_DISPLAY QT_QPA_PLATFORM
    version=$(notes-app --version)
    [[ $version == 'Vesper rolling ('*')' ]]
    test "$(notes-app -V)" = "$version"
    test "$(notes-app --build-info)" = "$version"
    test "$(notes-app -v --version)" = "$version"
    notes-app --help >help.txt
    grep -F -- '-v, --verbose' help.txt
    grep -F -- '-V, --version' help.txt
    test ! -d "$XDG_CONFIG_HOME/Vesper"
)
notes build
notes install
notes-app --version
test "$(grep -cx '# Vesper commands' "$HOME/.bashrc")" = 1
desktop="$XDG_DATA_HOME/applications/vesper.desktop"
grep -Fx "Exec=\"$HOME/.local/bin/notes-app\" %f" "$desktop"
terminal="$XDG_DATA_HOME/applications/vesper-terminal.desktop"
grep -Fx "Exec=\"$HOME/.local/bin/notes-app\" --terminal-uri %u" "$terminal"
grep -Fx 'MimeType=x-scheme-handler/vesper-notes;' "$terminal"
if notes-app --terminal-uri 'vesper-notes://terminal?workspace=Demo&folder=..'; then
    echo 'An invalid terminal link was accepted.' >&2
    exit 1
fi
if command -v desktop-file-validate >/dev/null; then
    desktop-file-validate "$desktop" "$terminal"
fi
if notes install unexpected || notes invalid; then
    echo 'The dispatcher accepted an invalid command.' >&2
    exit 1
fi

# Launch the GUI in an isolated workspace. It should stay open until timeout.
mkdir "Sample workspace"
note="Sample workspace/Open note.md"
echo 'Private test marker' >"$note"
for flag in '' -v --verbose; do
    status=0
    timeout 1s notes-app ${flag:+"$flag"} "$note" >stdout.txt 2>stderr.txt || status=$?
    test "$status" = 124
    test ! -s stdout.txt
    if grep -Fq 'Private test marker' stderr.txt; then exit 1; fi
    if [[ -n "$flag" ]]; then
        grep -F 'Indexed workspace' stderr.txt
        grep -F 'Loaded note' stderr.txt | grep -F 'Open note.md'
    elif grep -Fq '[notes-app ' stderr.txt; then
        echo 'Unexpected diagnostic output without --verbose.' >&2
        exit 1
    fi
done

# An existing unrelated command must survive a failed installation.
unlink "$HOME/.local/bin/notes-app"
echo unrelated > "$HOME/.local/bin/notes-app"
if "$root/packaging/install-linux.sh"; then
    echo 'The installer overwrote a conflicting command.' >&2
    exit 1
fi
grep -Fx unrelated "$HOME/.local/bin/notes-app"
