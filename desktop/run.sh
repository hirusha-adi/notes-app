#!/usr/bin/env bash
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
config=Release
tests=OFF
package=false
launch=true
while (($#)); do
    case "$1" in
        --debug) config=Debug ;;
        --release) config=Release ;;
        --build) launch=false ;;
        --test) tests=ON; launch=false ;;
        --package) package=true; launch=false ;;
        -h|--help)
            echo "Usage: ./run.sh [--debug|--release] [--build] [--test] [--package] [--] [workspace]"
            echo "Build and launch Vesper in Release mode. Build, test or package flags skip launch."
            exit 0 ;;
        --) shift; break ;;
        -*) echo "Unrecognized option $1. Use --help for usage." >&2; exit 2 ;;
        *) break ;;
    esac
    shift
done

build="$root/build/linux/$config"
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE="$config" -DBUILD_TESTING="$tests"
cmake --build "$build" --config "$config" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
if [[ $tests == ON ]]; then
    ctest --test-dir "$build" -C "$config" --output-on-failure --no-tests=error
fi
if [[ $package == true ]]; then
    cmake --install "$build" --config "$config" --prefix "$root/dist/linux-$config"
fi
if [[ $launch == true ]]; then
    binary="$build/notes-app"
    if [[ -x "$build/$config/notes-app" ]]; then
        binary="$build/$config/notes-app"
    fi
    exec "$binary" "$@"
fi
