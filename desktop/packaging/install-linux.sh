#!/usr/bin/env bash
# Install the staged Release build for the invoking user.
set -euo pipefail
root=$(dirname -- "$(dirname -- "$(realpath -- "$0")")")
stage="$root/dist/linux-Release"
bin="$HOME/.local/bin"
app="$HOME/.local/lib/vesper"
data="${XDG_DATA_HOME:-$HOME/.local/share}"

# Leave existing commands owned by other programs alone.
check_link() {
    local link=$1 target=$2
    if [[ -e "$link" || -L "$link" ]] && [[ $(readlink -- "$link") != "$target" ]]; then
        printf 'Cannot install over %s. Move the existing command and retry.\n' "$link" >&2
        exit 1
    fi
}
# Accept our original root launcher when upgrading a pre-split checkout.
if [[ $(readlink -- "$bin/notes" || true) != "${root%/desktop}/notes" ]]; then
    check_link "$bin/notes" "$root/notes"
fi
check_link "$bin/notes-app" "$app/notes-app"

mkdir -p -- "$bin" "$app" "$data/applications"
# Replace the executable atomically, including when an older copy is running.
tmp=$(mktemp "$app/.notes-app.XXXXXX")
trap 'rm -f -- "$tmp"' EXIT
install -m755 "$stage/bin/notes-app" "$tmp"
mv -T -- "$tmp" "$app/notes-app"
trap - EXIT
ln -sfnT -- "$root/notes" "$bin/notes"
ln -sfnT -- "$app/notes-app" "$bin/notes-app"

for file in vesper/{LICENSE,README.md,third-party/{LICENSE,OFL.txt}} \
            icons/hicolor/scalable/apps/vesper.svg; do
    install -Dm644 "$stage/share/$file" "$data/$file"
done
docs="$stage/share/vesper/docs"
install -Dm644 -t "$data/vesper/docs" "$docs"/*.md
install -Dm644 -t "$data/vesper/docs/screenshots" "$docs"/screenshots/*.png

# Desktop sessions can have a different PATH from interactive shells. Escape
# quoted Exec arguments for both the desktop entry and its command line.
launcher=$(printf %s "$bin/notes-app" | sed 's/\\/\\\\\\\\/g; s/["$\x60]/\\\\&/g; s/%/%%/g')
for desktop in vesper.desktop vesper-terminal.desktop; do
    while IFS= read -r line; do
        if [[ $line == Exec=notes-app\ * ]]; then
            printf 'Exec="%s" %s\n' "$launcher" "${line#Exec=notes-app }"
        else
            printf '%s\n' "$line"
        fi
    done < "$stage/share/applications/$desktop" > "$data/applications/$desktop"
done
if command -v update-desktop-database >/dev/null; then
    update-desktop-database "$data/applications" || echo 'Could not refresh desktop entries.' >&2
fi
scheme=x-scheme-handler/vesper-notes
if command -v xdg-mime >/dev/null && [[ -z $(xdg-mime query default "$scheme" || true) ]]; then
    xdg-mime default vesper-terminal.desktop "$scheme" || echo 'Could not register terminal links.' >&2
fi

# A child process cannot update its parent shell. Set up future shells only
# when needed, without accumulating duplicate entries on repeated installs.
add_path() {
    local profile=$1
    if ! grep -Fqx '# Vesper commands' "$profile" 2>/dev/null; then
        cat >> "$profile" <<'PROFILE'

# Vesper commands
case ":$PATH:" in
    *":$HOME/.local/bin:"*) ;;
    *) export PATH="$HOME/.local/bin:$PATH" ;;
esac
PROFILE
    fi
}
if [[ ":$PATH:" != *":$bin:"* ]]; then
    case "${SHELL##*/}" in
        bash)
            add_path "$HOME/.bashrc"
            for profile in .bash_profile .bash_login .profile; do
                if [[ -f "$HOME/$profile" || $profile == .profile ]]; then
                    add_path "$HOME/$profile"
                    break
                fi
            done
            ;;
        zsh) add_path "${ZDOTDIR:-$HOME}/.zshrc" ;;
        fish) "$SHELL" -c 'fish_add_path "$HOME/.local/bin"' ;;
        *) add_path "$HOME/.profile" ;;
    esac
    echo 'Open a new terminal to use the commands on PATH.'
fi
printf 'Installed %s and %s. Launch with notes-app.\n' "$bin/notes" "$bin/notes-app"
