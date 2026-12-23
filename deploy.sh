#!/bin/sh
# Run as userx. No credentials are passed on the command line or to the build.
set -eu
cd "$(dirname "$0")"
umask 077
if [ "$(id -u)" != 1000 ]; then
    echo 'Run as the deployment user (UID 1000).' >&2
    exit 1
fi
if [ ! -f .env ]; then
    echo 'Copy .env.example to .env and set your sign-in credentials first.' >&2
    exit 1
fi
chmod 600 .env
case ${1:-} in
    --keyring)
        # gh can use the host desktop keyring. Keep that keyring off the
        # container filesystem and only pass the active github.com token.
        runtime=${XDG_RUNTIME_DIR:-/run/user/1000}
        test -d "$runtime" || { echo 'Log in as userx to use its runtime directory.' >&2; exit 1; }
        NOTES_GH_DIR="$runtime/vesper-gh"
        export NOTES_GH_DIR
        mkdir -p "$NOTES_GH_DIR"
        chmod 700 "$NOTES_GH_DIR"
        tmp=$(mktemp "$NOTES_GH_DIR/token.XXXXXXXX")
        trap 'rm -f "$tmp"' EXIT
        gh auth token --hostname github.com >"$tmp"
        test -s "$tmp"
        mv "$tmp" "$NOTES_GH_DIR/vesper-keyring-token"
        ;;
    '') ;;
    *) echo 'Usage: ./deploy.sh [--keyring]' >&2; exit 2 ;;
esac
docker compose up --build --detach --force-recreate --wait --wait-timeout 180
