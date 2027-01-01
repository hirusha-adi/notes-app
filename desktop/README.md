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

Install **Git 2.28 or later** on PATH for workspace history, including when using a portable build. On Windows use Git for Windows. If Git is missing, editing and local backups still work. After installing Git, restart Vesper. It recognizes existing clones automatically. For a folder without a repository, choose **Settings → Git history → Set up Git**.

### Linux

Install a C++20 compiler, CMake 3.22 or later, Make or Ninja, and **Qt 6.5 or later** with Widgets, Concurrent and SVG. Qt Test is needed for tests and benchmarks. The additional image format plugins enable codecs such as WebP and TIFF.

On Arch Linux, install the dependencies and Vesper with

```sh
sudo pacman -S --needed base-devel git cmake ninja qt6-base qt6-svg qt6-imageformats
./notes install
```

On Debian or Ubuntu with Qt 6.5+ available, use

```sh
sudo apt install build-essential git cmake ninja-build qt6-base-dev qt6-svg-dev qt6-image-formats-plugins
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

Build products live under `build/linux/Release` or `build/windows/Release`. Use `--debug` to select a separate Debug directory. Builds use one compiler process at a time to keep peak memory low. Set `CMAKE_BUILD_PARALLEL_LEVEL` to increase parallelism on larger machines.

The Linux staging tree in `dist/linux-Release` uses your installed Qt libraries. Windows packaging stages `bin/notes-app.exe` and the Qt runtime under `dist/windows-Release`. Keep the whole directory together.

## Using Vesper

Without an argument, Vesper reopens the last workspace. On first launch it creates **Vesper Notes** in your system Documents folder with three editable notes if the folder does not exist. Opening an existing workspace skips the starter files. Click the workspace name at the top left to open, create or reveal a workspace.

- Select a note to open it in a tab. Drag tabs to reorder them. Right-click a file or folder to create, rename or move it to the system trash.
- Drag a note or folder onto another folder to move it. Hover over a closed folder to open it. Dropping onto a note moves the item into that note’s folder. To move it to the workspace root, drop it on the **Files** heading or empty space in the file list.
- Right-click a folder and choose **Open in terminal** to launch a separate terminal there. For a file, bookmark or sidebar search result, the terminal starts in the file’s parent folder. Right-click empty space in the file tree to use the workspace root. The terminal stays open when you quit Vesper.
- When the tabs no longer fit, drag the scrollbar beneath them or scroll over the tabs with a mouse wheel or trackpad. This keeps the current note open. Ctrl+Tab and Ctrl+Shift+Tab switch notes and bring the selected tab into view. The down arrow lists all open tabs.
- **New note** and **New folder** use the folder selected in the sidebar. Click empty space in the file list to clear the selection. With no folder selected, new items go in the open note’s folder, or at the workspace root if no note is open. The same rule applies to **Ctrl+N** and **Ctrl+Shift+N**.
- Live Preview reveals Markdown syntax on the active line. Click checkboxes to toggle tasks. The book button switches to a separate read-only view with rendered tables, lists and links. The buttons above the note switch between Live Preview, Source, Markdown only and Reading view. The status bar shows save state, counts and the current view.
- **Word Wrap** is on by default. Click it beside the view buttons to scroll long lines horizontally. On narrow panes, look for the bent arrow. Vesper remembers your choice for all tabs in this workspace without changing the Markdown.
- Press **Ctrl+Shift+M** or click **`</>`** beside the book icon to edit in **Markdown only**. This view uses plain monospace text and highlights the current line number. Blank lines count, and each wrapped line gets a single number. All markup, links, checkboxes and image references remain visible. Enter inserts a newline without continuing a list. The shortcut toggles back to Live Preview. Source mode keeps syntax styling if you prefer it.
- Choose **Settings → General → Default view for new tabs → Markdown only** to start new tabs in this mode. Each tab remembers its own view. Ctrl+E opens the rendered view and returns to your previous editor when pressed again.
- Link notes with `[[Note title]]`, `[[Folder/Note|display text]]` or standard relative Markdown links. Ctrl+click a link while editing, or click it in reading view. Explicit web and email links open in the system handler. Remote images and raw HTML are disabled.
- The left sidebar holds files, search and bookmarks. The right sidebar shows headings and outgoing links. Both can be hidden or resized. The quick search field in the sidebar shows up to 200 results, including filename matches and the first text match per file. Clearing the query cancels the scan.
- All four views default to **Full width**. Text expands with the pane, with 24 pixels of side padding that tapers to 12 pixels on narrow panes. Markdown only leaves a 12-pixel gap after the line numbers. To opt into a centered column, choose 740, 960 or 1,200 pixels under **Settings → Editor → Text width**.
- The sidebar shows file extensions by default. Toggle **Show file extensions** under **General**. The **Editor** page controls text size, Markdown only line numbers, indentation and list continuation.

On Linux, Vesper checks `TERMINAL` first, then system launchers and common terminal emulators. To pick a specific terminal, set `TERMINAL` to its executable name or full path without arguments before starting Vesper. Windows opens a new Command Prompt console for local folders and uses Windows PowerShell for UNC network paths.

When the [Docker container terminal](../README.md#container-terminal) is disabled, the browser offers **Open in local terminal**. This requires `notes install` on the computer running the browser and a local workspace with the same folder name as the server copy. The installer registers the `vesper-notes://` handler for your user. Allow the browser to open Vesper, select a local workspace if prompted, then check the full local path before confirming. Vesper uses the most recently opened matching workspace or a unique match from previous sessions. Hidden folders, links and paths outside that workspace are rejected. The terminal runs on your computer and receives only a working directory. This local action works independently of the container shell.

### Tags

Press **Ctrl+Alt+T**, use the tag icon above the editor or right-click a Markdown file and choose **Edit tags**. Enter one name or several separated by commas. Names can include Unicode letters, numbers, dots, hyphens, underscores, plus signs and slash-separated groups such as `project/atlas`. Press Enter to stage them, then **Done** to save. Click an existing tag to save and find other notes with it. **Remove** takes a tag off the current note. The dialog makes one undoable edit.

Tags live at the start of the note in a YAML `tags` field, so they follow the file through renames, backups and Git. Vesper recognizes a scalar, an inline list and a block list. It leaves ambiguous or unsupported headers untouched. The frontmatter must fit in 64 KiB.

```md
---
tags: ["work", "project/atlas"]
---

# Planning
```

Use **Ctrl+Alt+F** to focus the left sidebar. Enter `#work` or `tag:work` to find tagged files. A heading or hashtag in the body does not count. For multiple tags use **Ctrl+Shift+F → Filters → Tags**. A note must have every tag entered, ignoring case.

### Search and replace

**Ctrl+F** opens the right-hand Search panel for the current note. **Ctrl+H** shows the replacement field. Add Shift to either shortcut to start with **Search in other files** checked. Toggle the checkbox to change scope. Searches run in the background on saved Markdown, including frontmatter and sections outside the editor. Pending edits wait for the normal autosave. Search uses a built-in matcher on both platforms and never executes shell commands.

Matches are grouped by file with line numbers and highlighted snippets. Click a match to jump to that occurrence, or use Enter and Shift+Enter in Search, or **F3** and **Shift+F3**. Opening a result from reading view takes you to its Markdown source. **Filters** narrows results by file path and tags. Leave the search text empty to list matching files. The **?** button opens a pattern cheat sheet.

| Shell pattern | Matches |
| --- | --- |
| `*est` | Words ending in `est`, including `test` and `best` |
| `{t,l}est` | `test` or `lest` |
| `t?st` | One word character between `t` and `st` |
| `[a-z]est`, `[!b]est` | A range or a negated character class |
| `\*` | A literal asterisk |
| `Docs/**/*.md` | Markdown files in Docs and its subfolders |
| `*.md, *.markdown` | Either file pattern in an include or exclude field |

In text, Shell mode searches plain text anywhere. A wildcard `*` matches zero or more word characters and makes the pattern match whole words. **Aa** enables case sensitivity and **W** requires whole words. **Literal** treats punctuation as text. **Regex** accepts regular expressions such as `ticket-[0-9]+`. Searches are line-based and skip zero-width matches. Regex and variable-length shell patterns require individual lines of 8 MiB or less. Use Literal for longer lines.

Filename globs also work in the left sidebar and **Ctrl+O**. They match names with or without extensions. Use `/` for workspace-relative paths on either platform. In a file path, `*` stays within one directory and `**/` crosses any number of directories.

**Replace** changes one result and advances. **Replace all** asks for confirmation when several files will change. Replacement text is literal, including in Regex mode. Leave it blank to delete matches. The panel displays up to 10,000 matches. If a search is truncated or skips files, refine the filters before replacing all.

**Escape** closes the panel. **Ctrl+Z** still undoes the entire replacement, including edits to closed files. **Ctrl+Shift+Z** or **Ctrl+Y** redoes it. Undo later typing first. The panel also offers **Undo replacement** and the command palette has both actions. The last 20 replacement operations in this workspace session use temporary disk space for before and after copies of the changed files. Closing Vesper, switching workspaces or restoring a snapshot ends that history.

Vesper checks file contents before applying, undoing or redoing a replacement. If a file has changed, refresh results and review it. Each file is saved atomically. A reported write failure triggers rollback of earlier writes. A power loss or forced exit can interrupt a multi-file operation, so keep backups enabled.

### Color schemes

Open **Settings → Appearance**, click the palette beside Settings or search for **Appearance** in the command palette. Select a preview to try it across the entire window, including open notes. Use **Apply** or **Done** to save the choice in the workspace’s `config.json`. **Escape** or **Cancel** returns to the last saved scheme.

- **Iris** is the default. It uses a dark gray editor (`#1e1e1e`), slightly lighter sidebars (`#262626`) and flat violet accents for links and controls.
- **AMOLED** uses true black (`#000000`) for the editor, reading view, sidebars and tab strip.
- **Harbor** uses deep blue with teal accents. **Ember** uses warm brown with copper accents.
- **Porcelain** combines white with violet. **Parchment** pairs cream with green.

### Workspaces and settings

Choose **New workspace** from the workspace menu at the top left or press **Ctrl+P** and choose that command. Enter a name and select the parent folder. A new workspace starts with a local Git repository on `main`, a root `config.json` and hourly backups. Files stay unstaged until you choose to commit or push, or enable a Git schedule. This also applies to a newly created starter workspace.

**Already cloned your notes from GitHub?** Choose **Open workspace** with **Ctrl+Shift+O** and select the cloned folder containing `.git`, or run `notes-app "path to cloned folder"`. Vesper uses the checked-out branch, history and existing `origin` automatically. There is no setup step. An empty clone works too. Open the repository root so the workspace includes all its notes. Vesper never adopts a parent repository when you open a subfolder.

Opening a clone and browsing **Settings → Git history** leaves the working files, staging area and commits untouched. When you change a setting, **Apply** or **Done** creates `config.json` if the clone lacks one. For a plain folder, open **Settings** with **Ctrl+,** to create its configuration and set up backups. Choose **Git history → Set up Git** to create a repository there.

**Apply** saves to the `vesper` object in the workspace’s `config.json`. **Done** saves and closes. **Cancel** discards unapplied settings. Backups, restores, Git commands and **Save remote** run immediately. Vesper preserves unrelated JSON keys and refuses to overwrite malformed or concurrently changed configuration. Reopen Settings to pick up external changes. Vesper keeps this JSON file out of the notes list and leaves any separate Obsidian configuration alone. Window layout, tab positions, bookmarks, schedule timestamps and local Git permissions stay in per-user Qt settings.

### File history

Right-click a note and choose **File history** or open it through **Ctrl+P**. Select an earlier version to preview it and choose **Restore version** to replace just that note. A restore checks the saved version’s integrity and the current file for newer edits. It keeps a copy of your current note so you can undo the restore. Previews show up to 256 KiB. Restoration uses the whole file.

Vesper stores prior Markdown files under `_backups/.history` on the current device. Rapid autosaves retain the state at the start of a five-minute group. **Ctrl+S** with pending edits, tag changes, multi-file replacements and restores bypass that grouping. Vesper keeps up to 50 distinct versions per file with a 256 MiB budget, retaining at least the latest version even for a larger file. These versions stay out of Git and have independent retention from scheduled backups. Changes made with other tools bypass file history. Use full backups for deleted notes and attachments.

### Backups and recovery

Click **Backups** in the sidebar or choose **Settings → Backups**. **Back up now** makes a manual copy. By default Vesper takes a backup every hour and keeps scheduled copies for **two days**. Choose an interval of 1–8,760 whole hours and a **Keep for** period of 1–3,650 days, or disable the schedule. The first automatic backup is due after one interval.

After each successful scheduled backup, Vesper removes scheduled copies older than the selected period. Each day means 24 hours, so the two-day default covers the preceding 48 hours even across daylight saving changes. Manual copies and pre-restore safety copies remain until you explicitly delete them. The workspace setting `backup/keepDays` replaces the old count setting `backup/keep`. Older workspaces use two days until you choose a different period.

- Each copy in `_backups` contains ordinary files under `files/` and a SHA-256 integrity manifest. It includes notes, images, settings, hidden files, Git-ignored files and empty folders. Git metadata and the root `_backups` directory are excluded. Links, junctions and special files are skipped.
- Select a backup and click **Verify**, **Restore** or **Delete**. Restore saves pending edits, checks the selected copy and verifies an independent safety copy before replacing workspace files. Files added since the selected backup leave the working folder. Git metadata stays in place. Open tabs reload from disk. To undo a restore, restore the **Before restore** copy.
- To recover just one file, click **Open `_backups`** and copy it out of the appropriate `files/` folder. Leave the originals untouched. Unchanged files can share disk space between backups through hard links. These local copies share a disk with your notes. Keep a separate copy on another device for disk failure.
- Allow room for staging and a full safety copy. Close other editors and Vesper windows using the same workspace before restoring. If power is lost during a restore, preserve any `.vesper-stage-*` directories and check the latest verified safety copy before resuming work.

### Git history, push and pull

Use **Pull** and **Push** in the top toolbar for routine sync. **Push** saves open edits, stages eligible files, commits any changes and sends the current branch to the destination you confirm. If the network step fails, retry **Push** to send the local commit. Pressing **Push** on an unchanged workspace creates no empty commit.

Automatic commits and pushes default to off. Open **Settings → Git history** to create a manual commit with **Commit changes** or enable **Automatic local commits** and choose an interval of 1–8,760 hours. Editing a file, saving it, closing the app or running a backup creates no Git commit. Upgrading from the old automatic commit default requires fresh opt-in. Existing approved push schedules remain active. Vesper uses your Git identity if configured, with a local fallback.

If a repository already has uncommitted changes when first opened, automatic commits and scheduled pushes pause. Review the files, then use **Commit changes** to include them, or finish your work in Git and reopen the clean workspace. Automatic commits also stop if another tool has staged changes. Manual commits and **Push now** include staged, unstaged and new files.

Git records additions, modifications and deletions across the workspace, including `_images`, `config.json` and other non-Markdown files. It respects Git ignore rules and adds `/_backups/` to the root `.gitignore` on the first commit. Empty directories and ignored, untracked files are available through Backups.

Select a commit, using **Older** or **Newer** to page through long histories, and choose **Restore commit**. Vesper first creates a verified backup and commits outstanding changes. It restores the selected tracked files in a new commit on the current branch, preserving later history.

1. Check the existing `origin` shown in Git history. If you need to set one, enter an HTTPS or SSH repository URL or an absolute path to a local bare repository and select **Save remote**. Use a credential manager or SSH agent and establish trust in the host with Git beforehand. Pushes run without interactive prompts. Keep tokens and passwords out of the URL.
2. Choose **Push now** and confirm the destination for a single push. It commits local changes first and sends the current branch and its history. This can include private notes, images, configuration and previously deleted files.
3. For automatic pushes turn on **Scheduled Git push**, set a separate interval of at least one hour, then click **Apply** and approve the destination. Each scheduled push also commits pending changes, even when automatic local commits are off. Approval is local to this computer and workspace. Changing the saved remote clears it. A copied configuration alone cannot authorize a push.

**Git history** shows the last successful manual or scheduled push from this workspace on this computer. This timestamp stays local. Approving a destination, attempting a failed push or pulling changes leaves it unchanged.

If no supported `origin` is configured, the toolbar sync buttons open Git settings. A fresh clone with a supported origin can pull immediately. Hover to check the destination. Pull saves open notes, checks for a clean working tree and fetches the matching branch. It applies only fast-forward updates and reloads the file list and open notes. Commit or move local changes before pulling. If branches diverge or incoming files conflict with ignored files, resolve them in Git first.

To alternate between desktop and web, use a separate clone of the same branch on each machine. Choose **Pull** before editing, then **Push** when you finish on that machine. Wait for the successful push before switching devices. Each checkout keeps its own backups, push approvals and last successful push time.

Backup, commit and push schedules run while the workspace is open. Overdue work catches up after reopening, once edits are saved and dialogs close. The history icon indicates failures. Vesper never force-pushes or automatically merges remote changes. Use Git to reconcile diverged branches. Vesper refuses pushes of branches containing previously tracked `_backups` history. Advanced Git configurations, nested repositories, custom local receiver hooks and linked worktrees may require the Git CLI.

### Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+, | Workspace settings |
| Ctrl+P / Ctrl+O | Command palette / quick switcher |
| Ctrl+N / Ctrl+Shift+N | New note / new folder |
| Ctrl+Shift+O / Ctrl+Alt+D | Open workspace / today's note |
| Ctrl+S / Ctrl+W | Save now / close tab |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous tab |
| Alt+Left / Alt+Right | Back / forward in note history |
| Ctrl+Shift+M | Toggle Markdown only / Live Preview |
| Ctrl+E / Ctrl+Shift+E | Toggle reading view / source mode |
| Ctrl++ or Ctrl+= / Ctrl+- / Ctrl+0 | Zoom in / zoom out / reset editor text to the configured size |
| Ctrl+C / Ctrl+X | Copy or cut the selection, or the whole line when nothing is selected |
| Ctrl+B / Ctrl+I / Ctrl+K / Ctrl+Shift+X | Bold / italic / link / strikethrough |
| Ctrl+Enter / Tab / Shift+Tab | Toggle task / indent / outdent |
| Ctrl+Shift+I / Ctrl+V | Insert an image / paste |
| Ctrl+F / Ctrl+H | Find / replace in note |
| Ctrl+Shift+F / Ctrl+Shift+H | Find / replace across notes |
| F3 / Shift+F3 | Next / previous match |
| Ctrl+Alt+T / Ctrl+Alt+F | Edit tags / quick file and tag search |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo, including workspace replacements |
| Ctrl+D | Toggle bookmark |
| Ctrl+\ / Ctrl+Shift+\ | Toggle left / right sidebar |
| Ctrl+Alt+Left / Ctrl+Alt+Right | Previous / next section in a large note |
| F2 / F5 / F11 | Rename note / refresh files / full screen |

Zoom applies to all notes and reading views in the current window. Each step changes the scale by 10 percentage points, from 50% to 300%. It leaves the sidebars and saved workspace settings unchanged.

After copying or cutting a whole line, press **Ctrl+V** to insert it above the current line. The cursor stays in the same column on the original line. If you select text first, pasting replaces the selection.

### Images

Paste a screenshot, drop one or more files into the editor, or choose **Insert image**. Click a preview in Live Preview to show its corner handles and left, centre and right alignment controls. Dragging preserves aspect ratio. Undo also works for layout changes.

Imported files keep their original bytes. Clipboard pixels are encoded as PNG. Vesper computes SHA-256 over the stored bytes and writes `_images/<64 lowercase hex digits>-<filename>.<ext>` at the workspace root. It verifies existing candidates by content before reusing one, even when the new filename differs. Two visually identical images with different encodings may have different hashes.

References use percent-encoded paths relative to the note. A standalone image can carry its width in logical pixels and alignment in the alt text. For example, this line in `Projects/Plans.md` centres a 480-pixel image.

```md
![Lake|480|center](../_images/9b74e41642c7f513e7e520e33ab7d6dcdffba054ed0d6c473a7a6c092b10367b-lake.png)
```

The underlying link remains usable in ordinary Markdown readers, which may ignore the layout. Width zero means automatic sizing. Large previews fit the viewport. Raster support includes PNG, JPEG, BMP and GIF, plus WebP, TIFF and AVIF when the matching Qt decoder is available. Previews use a single frame and imports are limited to 64 megapixels. Only local images inside the workspace are displayed. Removing a reference leaves the shared image file intact.

## Storage and performance

- The explorer scans paths in the background. It includes `.md` and `.markdown` files and skips hidden directories, symbolic links, junctions, `_images` and the root `_backups` folder. F5 refreshes the list. Only the active tab is loaded at startup. Up to six recently used editors stay resident, with unsaved work protected from eviction.
- Write UTF-8 Markdown. Vesper preserves a UTF-8 BOM and conventional LF or CRLF endings. Mixed endings can be normalized on edit. Invalid UTF-8 and binary content are rejected.
- The editor lays out visible Markdown blocks on demand. Large files are opened in editable sections of approximately 512 KiB. Boundaries prefer line breaks and always respect UTF-8 code points. Use the slider or arrows below the note to jump. Find runs across sections. Line numbers in Markdown only continue across sections. After a jump into a large file, the gutter can briefly stay blank while Vesper counts preceding lines in the background. The outline, word and character counts, rendering context and undo history are local to the displayed section. A Markdown construct spanning a section boundary may render partially.
- Autosave starts after about 650 ms of inactivity, or 1.8 seconds for a paged note. Saves write a temporary file and replace the original atomically. Saving a large note streams unchanged bytes in bounded chunks and needs free space for the full replacement. Save time therefore scales with file size. Closing waits for pending imports and writes.
- External changes reload clean notes. Conflicting edits require a choice before saving or closing. A changed large file cannot be overwritten with a stale section. Save the section separately to recover your work. Moving or renaming an item updates local tabs and bookmarks. Markdown links stay as written.

## Development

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

## Credits

Vesper is an independent project inspired by [Obsidian's editing views](https://obsidian.md/help/edit-and-read) and [workspace layout](https://obsidian.md/help/sidebar). The application code uses the [MIT license](LICENSE). The bundled [Inter font](resources/fonts/OFL.txt) and [Lucide icons](resources/icons/LICENSE) retain their own licenses.
