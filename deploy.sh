#!/bin/sh
# Run as userx. No credentials are passed on the command line or to the build.
set -eu
cd "$(dirname "$0")"
umask 077
if [ ! -f .env ]; then
    echo 'Copy .env.example to .env and set your sign-in credentials first.' >&2
    exit 1
fi
build=--build
keyring=false
for option in "$@"; do
    case "$option" in
        --no-build) build=--no-build ;;
        --keyring) keyring=true ;;
        *) echo 'Usage: ./deploy.sh [--no-build] [--keyring]' >&2; exit 2 ;;
    esac
done

# Check the selected daemon. A rootless context can have any name, and
# DOCKER_HOST can point at a rootless socket from the default context.
security=$(docker info --format '{{range .SecurityOptions}}{{println .}}{{end}}')
if printf '%s\n' "$security" | grep -qx 'name=rootless'; then
    # Container 0 maps to the unprivileged owner of the daemon on the host.
    NOTES_CONTAINER_USER=0:0
else
    if [ "$(id -u)" != 1000 ]; then
        echo 'Run as the deployment user (UID 1000) for rootful Docker.' >&2
        exit 1
    fi
    NOTES_CONTAINER_USER=1000:1000
fi
export NOTES_CONTAINER_USER
chmod 600 .env
if [ "$keyring" = true ]; then
    # gh can use the host desktop keyring. Keep that keyring off the
    # container filesystem and only pass the active github.com token.
    runtime=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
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
fi
docker compose up "$build" --detach --force-recreate --wait --wait-timeout 180
