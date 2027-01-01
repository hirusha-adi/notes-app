# Development and testing

[Source map](#source-map) · [Desktop](#desktop-development) · [Local web server](#run-the-web-app-locally) · [Web tests](#web-tests-and-benchmarks)

## Source map

| Path | Responsibility |
| --- | --- |
| `desktop/` | Qt Widgets app, native installers, tests and shared C++ modules |
| `web/core/` | Small Qt Core/Gui worker using the same storage, Git, backup, search, image and tag implementations |
| `web/terminal/` | Linux pseudo-terminal supervisor and shell restrictions |
| `web/server/` | Node HTTP service, sessions, filesystem boundaries, serialized operations and schedules |
| `web/client/` | TypeScript UI and CodeMirror editor, using the desktop font, icons and starter notes |
| `web/tests/` | File, session, Git and browser integration tests and benchmarks |
| `Dockerfile`, `compose.yaml`, `deploy.sh` | Container build, persistent mounts and host deployment |

## Desktop development

Install the [desktop build dependencies](desktop.md#build-dependencies). From the repository root, run `./desktop/run.sh --test` on Linux or `.\desktop\run.cmd --test` on Windows. For the paths and commands below, switch to the `desktop/` directory.

The application uses C++20, CMake and Qt 6. All fonts and icons are bundled. There is no network step during compilation.

| Path | Responsibility |
| --- | --- |
| `src/workspace` | Folder enumeration, quick search, settings and first launch |
| `src/search` | Tag metadata, shell patterns, content scanning and reversible replacement |
| `src/backups` | Snapshot creation, verification, retention and reversible restore |
| `src/history` | Git operations and per-workspace scheduling |
| `src/storage` | UTF-8 page boundaries, conflict checks and atomic writes |
| `src/editor` | Live layout, Markdown commands, drag and drop, image controls |
| `src/images` | Hashing, deduplication, reference syntax and bounded decoding |
| `src/reader` | Read-only GitHub Markdown rendering and safe local image resources |
| `src/ui` | Native window, theme, file tree, commands, tabs and save coordination |
| `tests` | Qt Test suites and a separate performance workload |

For a direct CMake development build, use

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/dev --parallel 1
ctest --test-dir build/dev --output-on-failure
```

Run the repeatable Linux benchmark after `./run.sh --test` with

```sh
cmake --build build/linux/Release --target vesper_benchmark --parallel 1
QT_QPA_PLATFORM=offscreen build/linux/Release/vesper_benchmark
```

The harness creates a temporary workspace with a roughly 128 MiB active file and 5,000 additional directory entries backed by ten hard-linked groups of roughly 8 MiB each. It requires a temporary filesystem supporting hard links and about 500 MiB of free space. Corpus creation is excluded from timing. The workload measures startup through indexing and first paint, 100 keystrokes with repaint, a full local history checkpoint and atomic save, section navigation and reading view. Linux also reports resident and anonymous memory. This measures path-count scaling and active-note costs. Disk throughput when scanning unique files is a separate workload.

### Observed Linux performance

These are medians from five Release runs on an AMD Ryzen 7 5700X with Arch Linux, Qt 6.12.1, XCB under Xvfb and a memory-backed temporary directory. The read and write measurements will vary with storage, content and system load. Startup starts immediately before creating QApplication and excludes process loading.

| Measurement | Median |
| --- | ---: |
| Index 5,001 paths and paint the first section | 149 ms |
| Keystroke and forced repaint, median of each run | 0.69 ms |
| Keystroke and forced repaint, 95th percentile of each run | 1.08 ms |
| Save changes to the roughly 128 MiB note including local history | 201 ms |
| Navigate to the next section | 35 ms |
| Switch to rendered reading view | 75 ms |
| Initial resident memory including shared mappings | 110 MiB |
| Initial anonymous resident memory | 35 MiB |

## Run the web app locally

Use Linux with Node.js 24+, npm, Git, CMake 3.22+, a C++20 compiler, Qt 6.5+ Core and Gui development libraries, and libseccomp development headers. On Debian 13 install `git cmake make g++ qt6-base-dev qt6-image-formats-plugins libseccomp-dev` and a suitable Node.js distribution.

1. Copy `.env.example` to `.env` in the repository root. Set `NOTES_USERNAME` and `NOTES_PASSWORD` to separate development credentials.
2. Point `NOTES_DATA_DIR` at a dedicated, writable directory using its absolute path. Each workspace goes in a subdirectory.
3. For local HTTP, keep the default loopback address, leave `NOTES_PUBLIC_ORIGIN` and `NOTES_TRUSTED_PROXIES` blank, and set `NOTES_COOKIE_SECURE=false`. Only loopback development allows a blank `NOTES_DISCORD_WEBHOOK_URL` for password-only sign-in. For Docker or public access, use the [server setup guide](web.md).

Build and start the app from the repository root.

```sh
cd web
npm ci
npm run build
npm start
```

Visit `http://127.0.0.1:8080`. After TypeScript or CSS edits, run `npm run client` and restart the server. After C++ changes, use `npm run core` for the workspace worker or `npm run terminal` for the Linux shell helper. The terminal integration tests require the same kernel features as Docker. The Node server uses only built-in modules. Development packages stay in the build stage.

## Web tests and benchmarks

```sh
# From web/, after building
npm test
npx playwright install chromium
npm run test:browser
node tests/benchmark.mjs
# After building the Docker image
python3 tests/credentials.py vesper-web:local
python3 tests/compose.py  # Temporary mounts, network and credentials
node tests/https.mjs     # Test the Caddy example with a private CA on loopback
```

The test suites use disposable workspaces and local bare Git remotes. Discord delivery is simulated locally, including in the Compose and HTTPS tests. No real webhook is needed. The benchmark creates a roughly 128 MiB active note and 5,000 smaller notes and drives Chromium. Allow space for the input, its local history checkpoint and its atomic replacement. See the [native benchmark](#observed-linux-performance) for the desktop workload.
