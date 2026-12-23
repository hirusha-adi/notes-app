# Vesper

A personal Markdown notebook for Linux and Windows. Vesper uses native Qt Widgets, keeps your notes in ordinary folders and runs offline. There is no account, sync service, database or web runtime.

![Vesper on Linux with the file explorer, live Markdown editor and outline open](docs/preview.png)

## Build, install and launch

Vesper follows `main` as a rolling release. After installing the [build dependencies](#build-dependencies), run **`./notes install`** on Linux or **`.\notes.cmd install`** on Windows from the checkout. This first command compiles the optimized Release build, installs it for your user and puts both commands on PATH. Open a new terminal if your current one has not picked up the PATH change.

| Command | What it does |
| --- | --- |
| `notes build` | Compile the current checkout without installing or launching it. |
| `notes install` | Build and install, or update your installed copy. |
| `notes-app` | Open Vesper in the last workspace. |
| `notes-app "path to folder or note.md"` | Open a workspace or Markdown file directly. |
| `notes-app -v` or `notes-app --verbose` | Open the app with diagnostic messages on standard error. |
| `notes-app --version` or `notes-app -V` | Print the rolling build’s Git revision and exit. |
| `notes-app --help` | List the available flags and exit. |

Both commands work from any directory after installation. For a build before the first install, run `./notes build` or `.\notes.cmd build`. Keep the checkout for future builds. The installed app runs independently of it.

- **Linux** installs the commands in `~/.local/bin`, the app in `~/.local/lib/vesper` and a Vesper desktop entry under `$XDG_DATA_HOME` (normally `~/.local/share`). If the bin directory is missing from PATH, the installer sets it up for future shells. To use it immediately in Bash or Zsh, run `export PATH="$HOME/.local/bin:$PATH"`.
- **Windows** installs the app and its Qt runtime under `%LOCALAPPDATA%\Programs\Vesper`, registers its `bin` directory on your user PATH and adds a Start menu shortcut. Close Vesper before updating on Windows.

To update a clean checkout, run `git pull --ff-only` in the repository, then `notes install`. The scripts use the source on disk and leave your notes and settings in place. There are no numbered releases.

### Diagnostics

Use `notes-app -v "path to folder or note.md"` to see elapsed times, the Qt platform, workspace and note paths, indexing counts, saves and image imports. To capture these messages, run `notes-app --verbose 2>notes.log`. The app omits note contents. Review paths and filenames before sharing a log.

`--version` and its compatibility alias `--build-info` print `Vesper rolling (<commit>)` without opening a window. Builds from an exported source tree without Git metadata report `local`.

## Build dependencies

### Linux

Install a C++20 compiler, CMake 3.22 or later, Make or Ninja, and **Qt 6.5 or later** with Widgets, Concurrent and SVG. Qt Test is needed for tests and benchmarks. The additional image format plugins enable codecs such as WebP and TIFF.

On Arch Linux, install the dependencies and Vesper with

```sh
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-svg qt6-imageformats
./notes install
```

On Debian or Ubuntu with Qt 6.5+ available, use

```sh
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-svg-dev qt6-image-formats-plugins
./notes install
```

If your distribution has an older Qt, install a recent GCC desktop kit with the [Qt installer](https://www.qt.io/download-qt-installer-oss) and point `CMAKE_PREFIX_PATH` at its `gcc_64` folder. Install the matching Wayland plugin for a native Wayland session.

### Windows

Install Git, CMake 3.22+ on PATH, Visual Studio 2022 Build Tools with **Desktop development with C++** and a Windows SDK. Use the Qt installer to add an x64 MSVC desktop kit (Qt 6.5+), SVG and the additional image format plugins. In PowerShell or Command Prompt, run

```powershell
.\notes.cmd install
```

The launcher uses PowerShell and looks under `C:\Qt` and `$HOME\Qt`. If needed, set `CMAKE_PREFIX_PATH` to the installed kit directory, for example `C:\Qt\6.8.3\msvc2022_64`.

## Development commands

The original launch scripts remain available for development. Running `./run.sh` or `.\run.cmd` builds and launches directly from the checkout.

| Action | Linux | Windows |
| --- | --- | --- |
| Open a folder | `./run.sh ~/Notes` | `.\run.cmd "D:\My Notes"` |
| Open a Markdown file | `./run.sh ~/Notes/Ideas.md` | `.\run.cmd "D:\My Notes\Ideas.md"` |
| Build only | `./notes build` | `.\notes.cmd build` |
| Build and launch a debug build | `./run.sh --debug` | `.\run.cmd --debug` |
| Run the tests | `./run.sh --test` | `.\run.cmd --test` |
| Test and stage a release build | `./run.sh --test --package` | `.\run.cmd --test --package` |
| Identify the Git checkout | `./run.sh -- --version` | `.\run.cmd -- --version` |

Build products live under `build/linux/Release` or `build/windows/Release`. Use `--debug` to select a separate Debug directory. Set `CMAKE_BUILD_PARALLEL_LEVEL` to adjust the default of four parallel jobs.

The Linux staging tree in `dist/linux-Release` uses your installed Qt libraries. Windows packaging stages `bin/notes-app.exe` and the Qt runtime under `dist/windows-Release`. Keep the whole directory together. GitHub Actions exercises the commands on both platforms and archives the Windows deploy tree.

## Using Vesper

Without an argument, Vesper reopens the last workspace. On first launch it creates **Vesper Notes** in your system Documents folder with three editable notes if the folder does not exist. Opening an existing workspace skips the starter files. Use the folder button or the workspace name at the bottom left to switch folders.

- Select a note to open it in a tab. Drag tabs to reorder them. Right-click a file or folder to create, rename or move it to the system trash.
- **New note** and **New folder** use the folder selected in the sidebar. Click empty space in the file list to clear the selection. With no folder selected, new items go in the open note’s folder, or at the workspace root if no note is open. The same rule applies to **Ctrl+N** and **Ctrl+Shift+N**.
- Live Preview reveals Markdown syntax on the active line. Click checkboxes to toggle tasks. The book button switches to a separate read-only view with rendered tables, lists and links. The status bar and note menus offer all four views.
- Press **Ctrl+Shift+M** or click **`</>`** beside the book icon to edit in **Markdown only**. This view uses plain monospace text and highlights the current line number. Blank lines count, and each wrapped line gets a single number. All markup, links, checkboxes and image references remain visible. Enter inserts a newline without continuing a list. The shortcut toggles back to Live Preview. Source mode keeps syntax styling if you prefer it.
- Choose **Settings → Default view for new tabs → Markdown only** to start new tabs in this mode. Each tab remembers its own view. Ctrl+E opens the rendered view and returns to your previous editor when pressed again.
- Link notes with `[[Note title]]`, `[[Folder/Note|display text]]` or standard relative Markdown links. Ctrl+click a link while editing, or click it in reading view. Explicit web and email links open in the system handler. Remote images and raw HTML are disabled.
- The left sidebar holds files, search and bookmarks. The right sidebar shows headings and outgoing links. Both can be hidden or resized. Search streams through saved content on demand, showing filename matches and the first text match per file, up to 200 results. Clearing the query cancels the scan.
- Geometry, tab positions, bookmarks and preferences are stored separately using Qt's per-user settings. You can copy or back up the workspace without them.

### Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+P / Ctrl+O | Command palette / quick switcher |
| Ctrl+N / Ctrl+Shift+N | New note / new folder |
| Ctrl+Shift+O / Ctrl+Alt+D | Open workspace / today's note |
| Ctrl+S / Ctrl+W | Save now / close tab |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous tab |
| Alt+Left / Alt+Right | Back / forward in note history |
| Ctrl+Shift+M | Toggle Markdown only / Live Preview |
| Ctrl+E / Ctrl+Shift+E | Toggle reading view / source mode |
| Ctrl+B / Ctrl+I / Ctrl+K / Ctrl+Shift+X | Bold / italic / link / strikethrough |
| Ctrl+Enter / Tab / Shift+Tab | Toggle task / indent / outdent |
| Ctrl+Shift+I / Ctrl+V | Insert an image / paste |
| Ctrl+F / F3 / Shift+F3 | Find in note / next / previous |
| Ctrl+Shift+F / Ctrl+D | Search workspace / toggle bookmark |
| Ctrl+\ / Ctrl+Shift+\ | Toggle left / right sidebar |
| Ctrl+Alt+Left / Ctrl+Alt+Right | Previous / next section in a large note |
| F2 / F5 / F11 | Rename note / refresh files / full screen |

### Images

Paste a screenshot, drop one or more files into the editor, or choose **Insert image**. Click a preview in Live Preview to show its corner handles and left, centre and right alignment controls. Dragging preserves aspect ratio. Undo also works for layout changes.

Imported files keep their original bytes. Clipboard pixels are encoded as PNG. Vesper computes SHA-256 over the stored bytes and writes `_images/<64 lowercase hex digits>-<filename>.<ext>` at the workspace root. It verifies existing candidates by content before reusing one, even when the new filename differs. Two visually identical images with different encodings may have different hashes.

References use percent-encoded paths relative to the note. A standalone image can carry its width in logical pixels and alignment in the alt text. For example, this line in `Projects/Plans.md` centres a 480-pixel image.

```md
![Lake|480|center](../_images/9b74e41642c7f513e7e520e33ab7d6dcdffba054ed0d6c473a7a6c092b10367b-lake.png)
```

The underlying link remains usable in ordinary Markdown readers, which may ignore the layout. Width zero means automatic sizing. Large previews fit the viewport. Raster support includes PNG, JPEG, BMP and GIF, plus WebP, TIFF and AVIF when the matching Qt decoder is available. Previews use a single frame and imports are limited to 64 megapixels. Only local images inside the workspace are displayed. Removing a reference leaves the shared image file intact.

## Storage and performance

- The explorer scans paths in the background. It includes `.md` and `.markdown` files and skips hidden directories, symbolic links, junctions and `_images`. F5 refreshes the list. Only the active tab is loaded at startup. Up to six recently used editors stay resident, with unsaved work protected from eviction.
- Write UTF-8 Markdown. Vesper preserves a UTF-8 BOM and conventional LF or CRLF endings. Mixed endings can be normalized on edit. Invalid UTF-8 and binary content are rejected.
- The editor lays out visible Markdown blocks on demand. Large files are opened in editable sections of approximately 512 KiB. Boundaries prefer line breaks and always respect UTF-8 code points. Use the slider or arrows below the note to jump. Find runs across sections. Line numbers in Markdown only continue across sections. After a jump into a large file, the gutter can briefly stay blank while Vesper counts preceding lines in the background. The outline, word and character counts, rendering context and undo history are local to the displayed section. A Markdown construct spanning a section boundary may render partially.
- Autosave starts after about 650 ms of inactivity, or 1.8 seconds for a paged note. Saves write a temporary file and replace the original atomically. Saving a large note streams unchanged bytes in bounded chunks and needs free space for the full replacement. Save time therefore scales with file size. Closing waits for pending imports and writes.
- External changes reload clean notes. Conflicting edits require a choice before saving or closing. A changed large file cannot be overwritten with a stale section. Save the section separately to recover your work. Renaming a file updates local tabs and bookmarks but does not rewrite links in other notes.

## Development

The application uses C++20, CMake and Qt 6. All fonts and icons are bundled. There is no network step during compilation.

| Path | Responsibility |
| --- | --- |
| `src/workspace` | Folder enumeration, streaming search and first launch |
| `src/storage` | UTF-8 page boundaries, conflict checks and atomic writes |
| `src/editor` | Live layout, Markdown commands, drag and drop, image controls |
| `src/images` | Hashing, deduplication, reference syntax and bounded decoding |
| `src/reader` | Read-only GitHub Markdown rendering and safe local image resources |
| `src/ui` | Native window, theme, file tree, commands, tabs and save coordination |
| `tests` | Qt Test suites and a separate performance workload |

For a direct CMake development build, use

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/dev --parallel 4
ctest --test-dir build/dev --output-on-failure
```

Run the repeatable Linux benchmark after `./run.sh --test` with

```sh
cmake --build build/linux/Release --target vesper_benchmark --parallel 4
QT_QPA_PLATFORM=offscreen build/linux/Release/vesper_benchmark
```

The harness creates a temporary workspace with a roughly 128 MiB active file and 5,000 additional directory entries backed by ten hard-linked groups of roughly 8 MiB each. It requires a temporary filesystem supporting hard links and about 350 MiB of free space. Corpus creation is excluded from timing. The workload measures startup through indexing and first paint, 100 keystrokes with repaint, an atomic save, section navigation and reading view. Linux also reports resident and anonymous memory. This measures path-count scaling and active-note costs. Disk throughput when scanning unique files is a separate workload.

### Observed Linux performance

These are medians from five Release runs on an AMD Ryzen 7 5700X with Arch Linux, Qt 6.12.1, XCB under Xvfb and a memory-backed temporary directory. The read and write measurements will vary with storage, content and system load. Startup starts immediately before creating QApplication and excludes process loading.

| Measurement | Median |
| --- | ---: |
| Index 5,001 paths and paint the first section | 169 ms |
| Keystroke and forced repaint, median of each run | 0.73 ms |
| Keystroke and forced repaint, 95th percentile of each run | 1.20 ms |
| Save changes to the roughly 128 MiB note | 91 ms |
| Navigate to the next section | 40 ms |
| Switch to rendered reading view | 72 ms |
| Initial resident memory including shared mappings | 106 MiB |
| Initial anonymous resident memory | 33 MiB |

## Credits

Vesper is an independent project inspired by [Obsidian's editing views](https://obsidian.md/help/edit-and-read) and [workspace layout](https://obsidian.md/help/sidebar). The application code uses the [MIT license](LICENSE). The bundled [Inter font](resources/fonts/OFL.txt) and [Lucide icons](resources/icons/LICENSE) retain their own licenses.
