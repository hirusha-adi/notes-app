# Vesper Notes

Vesper stores your notes as plain Markdown files. Work offline on Linux or Windows, or edit from a browser with the optional self-hosted web app.

## Desktop quick start

Install the [build dependencies](docs/desktop.md#build-dependencies), then choose a command to run from the repository root.

**Linux**

```sh
# Build and install for your user
./notes install

# Build only
./notes build

# Build and run without installing
./desktop/run.sh

# Show launcher help
./notes help
```

**Windows (PowerShell)**

```sh
# Build and install for your user
.\notes.cmd install

# Build only
.\notes.cmd build

# Build and run without installing
.\desktop\run.cmd

# Show launcher help
.\notes.cmd help
```

After installation, open a new terminal and launch Vesper with `notes-app`. Run `notes install` again after updating the checkout.

```sh
# Reopen the last workspace
notes-app

# Open a folder or Git clone
notes-app "path/to/Notes"

# Open a single note
notes-app "path/to/Notes/Plan.md"
```

## Web server

The Linux Docker Compose setup serves one personal account. Keep each workspace in its own folder under `NOTES_DATA_DIR`. Follow the [server setup guide](docs/web.md) to prepare `.env`, HTTPS and Discord sign-in codes, then run `./deploy.sh`. The reverse proxy connects to `hirusha-notes-app:8080` on the `intranet_1` Docker network.

For a local Node.js server at `http://127.0.0.1:8080`, follow the [development setup](docs/development.md#run-the-web-app-locally).

## Screenshots

| Desktop · Live Preview | Web · Reading view |
| --- | --- |
| [![Markdown checklist and highlighted code in the Iris theme](docs/screenshots/desktop.png)](docs/screenshots/desktop.png) | [![The same note rendered in the Porcelain theme](docs/screenshots/web.png)](docs/screenshots/web.png) |

## Features

- **Editing** — Live Preview, syntax-highlighted Source, Markdown only with line numbers, Reading view and one-click Word Wrap.
- **Markdown** — Task checkboxes, list continuation, tables, fenced code, formatting shortcuts and whole-line copy, cut and paste.
- **Organization** — Multiple workspaces, daily notes, bookmarks, reorderable tabs, drag-and-drop files and folders, and YAML tags.
- **Navigation** — Command palette, quick switcher, back and forward history, wiki links, heading outline and outgoing links.
- **Search and replace** — Literal text, wildcards, regular expressions, path and tag filters, match previews and undo across files.
- **Images** — Paste or drop images, resize and align them, and reuse identical files through relative Markdown links.
- **Storage** — Autosave, external change detection, conflict warnings and editable sections for large files.
- **Recovery** — Per-note history, scheduled and manual backups, integrity checks, safety copies before restore and individual file downloads on the web.
- **Git** — Commit history, fast-forward pulls, confirmed pushes, optional schedules and restoration of earlier commits.
- **Appearance** — Six color schemes, adjustable font sizes, text width and indentation, desktop zoom, resizable sidebars and full screen.
- **Terminals** — Open a local terminal from the file tree or use a password-protected shell in the Docker container.

[Desktop guide](docs/desktop.md) · [Keyboard shortcuts](docs/desktop.md#shortcuts) · [Sync and recovery](docs/workspaces.md) · [Web deployment](docs/web.md) · [Development and tests](docs/development.md) · [MIT license](LICENSE)
