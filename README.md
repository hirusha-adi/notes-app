# Vesper Notes

Vesper is a personal Markdown notebook for Linux, Windows and the browser. The native Qt app runs offline. The optional self-hosted web app uses a single login. Both work directly with ordinary Markdown, images and Git repositories. The rolling build follows `main`.

![Vesper desktop with a workspace open](desktop/docs/preview.png)

[Browser editor](web/docs/preview.png) · [Sign in](web/docs/login.png) · [Git on a phone](web/docs/mobile-git.png)

## Use one repository at home and away

Keep a separate clone of the **same branch** on your computer and on the server. Open the repository root in each client. A fresh clone with a supported `origin` immediately shows **Pull** in the top bar. There is no need to push first or enable a schedule.

1. At home, click **Pull**, edit your notes, then open **Git history** in the left sidebar. Use **Commit changes** for a custom message or let Vesper commit after five idle seconds. **Push now** saves and commits any remaining changes, then pushes the branch. Wait for the success message.
2. Away from home, sign in, open the corresponding server workspace, and click **Pull** before editing. Finish with **Push now**.
3. Back home, click **Pull** to reload the files and open tabs. The last push date is local to the checkout that actually pushed.

If starting from scratch, create a desktop workspace, create an empty private GitHub repository, set its HTTPS or SSH URL under **Git history → Save remote**, then push from desktop. Clone that repository on the server. Avoid independently creating two repositories with different initial commits.

Pull requires a clean working tree and performs a fast-forward only. If either copy has outstanding edits, commit or move them first. If both copies have independent commits, use Git to reconcile the branches in one clone, push, then pull on the other device. Vesper will never force-push or discard a conflicting browser edit. An existing dirty clone initially pauses automatic commits and scheduled pushes for review. The server checks again on restart. Once Vesper has committed in a workspace, it also checks for external changes once a minute while automatic commits are enabled.

Both clients preserve the checked-out branch and use Git's ignore rules. A commit includes non-ignored new files, staged and unstaged changes, and deletions across the workspace. Review private files before the first push. Vesper protects `_backups/` from new commits and refuses to push a branch whose history already contains that folder.

## Native desktop

The [desktop guide](desktop/README.md) includes the Linux package commands, Windows Qt setup, keyboard shortcuts, image format, search syntax, settings and recovery instructions. Install Git 2.28+, Qt 6.5+ with Widgets, Concurrent and SVG, a C++20 compiler and CMake 3.22+. On Windows use the matching MSVC Qt kit and Visual Studio C++ Build Tools.

| Action | Linux | Windows |
| --- | --- | --- |
| Build optimized binaries | `./notes build` | `.\notes.cmd build` |
| Build, install and set up PATH | `./notes install` | `.\notes.cmd install` |
| Launch | `notes-app` | `notes-app` |
| Build and run from source | `./desktop/run.sh` | `.\desktop\run.cmd` |
| Run the desktop suite | `./desktop/run.sh --test` | `.\desktop\run.cmd --test` |

Open a new shell after the first install. Run `notes-app "/path/to/Personal"` to open an existing clone, `notes-app -v` or `notes-app --verbose` for diagnostics and `notes-app --version` to print the rolling Git revision. To update, pull this source checkout and run `notes install`. Builds default to one compiler job.

## Web deployment on plzhackme

Use a Linux Docker host with Docker Compose, Git and the GitHub CLI. The deployment script selects the container user based on the active Docker daemon. With [rootless Docker](https://docs.docker.com/engine/security/rootless/uid-gid-mapping/), container UID/GID 0 maps to the unprivileged user running the daemon. With a standard rootful daemon, the service uses 1000:1000. Keep the bind mounts and login file owned by `userx`. The service drops all capabilities, enables [no-new-privileges](https://docs.docker.com/reference/cli/docker/container/run/#optional-security-options---security-opt), uses a read-only root filesystem and requests a 1 GiB memory limit. The web app serves local assets and a same-origin API. No third-party login, CDN or database is needed.

### Prepare the workspaces

Create the data directory once with appropriate ownership. On the intended host run the first line with sudo, then run the rest as `userx` (UID 1000). Replace `OWNER/REPO` with your notes repository.

```sh
sudo install -d -m 0700 -o userx -g "$(id -gn userx)" /srv/hirusha-notes-data
gh auth status --hostname github.com
gh repo clone OWNER/REPO /srv/hirusha-notes-data/Personal
```

Each **immediate, non-hidden subdirectory** is a separate workspace. Mount the parent directory, keep the app checkout elsewhere and put only trusted workspaces here. Existing standalone clones keep their history and origin. Plain folders are initialized as Git repositories with an initial snapshot. An empty data directory gets a starter workspace. Use **New workspace** in the browser to add another. If a workspace already exists, skip the clone command.

### Configure and start

If upgrading from the old `notes` service, run `docker compose down` in the old checkout before pulling this change. This keeps both services from writing to the same workspaces. Update the proxy upstream to `http://hirusha-notes-app:8080` and run `./deploy.sh --no-build` to reuse the existing image.

Run as `userx` in the application checkout. Use the same Docker daemon as your reverse proxy. Check that the external network `intranet_1` exists on that daemon. If setting up a new host, create the network with `docker network create intranet_1` and attach the proxy to it.

```sh
docker network inspect intranet_1 --format '{{.Name}}'
cp -n .env.example .env
chmod 600 .env
${EDITOR:-vi} .env
./deploy.sh
```

If `vesper-web:local` has already built successfully and only Compose or login settings have changed, use `./deploy.sh --no-build`. Add `--keyring` when needed. Both commands detect rootless Docker. If running Compose directly **on a rootless daemon**, use `NOTES_CONTAINER_USER=0:0 docker compose up -d --no-build --wait`. The script handles that option for you.

Set `NOTES_USERNAME` and `NOTES_PASSWORD` to your own credentials. Empty values prevent startup. Use single quotes for literal special characters. Set `NOTES_PUBLIC_ORIGIN` to the exact external HTTPS origin, such as `https://notes.example.org`. Keep `NOTES_COOKIE_SECURE=true` for HTTPS. The service exposes port 8080 only on `intranet_1`. No host port is published. Point the HTTPS reverse proxy on this network to `http://hirusha-notes-app:8080`, forward the original Host and allow long Git requests and image uploads. For example, with Caddy attached to this network, replace the hostname in

```caddy
notes.example.org {
    reverse_proxy hirusha-notes-app:8080
}
```

Compose mounts the login file as a [file secret](https://docs.docker.com/compose/how-tos/use-secrets/). Credentials stay outside the build context and the notes volume. To rotate them, edit `.env` and run the same deployment command again. Recreating the container invalidates existing sessions. Sessions expire after 12 hours. Sign out via the workspace menu. For a local HTTP test using the Node development server below, use `NOTES_COOKIE_SECURE=false` and leave the public origin blank. Never expose plain HTTP directly to the Internet.

### GitHub credentials

The default deployment mounts `/home/userx/.config/gh` read-only. If your GitHub CLI uses file-backed authentication, `./deploy.sh` uses the active GitHub account there. Override `NOTES_GH_DIR` if needed. The helper makes a temporary copy of `hosts.yml` for CLI compatibility, answers credential requests only for HTTPS on github.com and leaves the host login untouched.

[GitHub CLI can use an OS credential store](https://cli.github.com/manual/gh_auth_login). If the account uses a keyring, run **`./deploy.sh --keyring`** as the signed-in user. It exports only the active github.com token to a private file in that user's runtime directory and mounts the directory read-only. Rerun that command after a token change or when the runtime directory is recreated, including after a reboot. The container can use this credential with the same GitHub access as that login. Only run trusted builds. No home-directory, SSH key or Docker socket mount is required.

The web service accepts github.com HTTPS and standard GitHub SSH origins. For SSH-style GitHub origins it transfers over authenticated HTTPS while keeping the original URL in Git. Desktop also supports its local Git credentials, SSH agents and local bare repositories. Linked worktrees, nested repositories and advanced Git settings may require the Git CLI. To run locally without GitHub, point `NOTES_GH_DIR` at an empty readable directory and leave push disabled.

Inspect the deployment with `docker compose ps`, `docker compose logs --tail=100 hirusha-notes-app` and `docker compose exec -T hirusha-notes-app node -e "fetch('http://127.0.0.1:8080/healthz').then(r=>console.log(r.status))"`. Stop it with `docker compose down`. The bind-mounted repositories and backups remain on the host.

## Editing, settings and recovery

- The clients share Live Preview, syntax-highlighted Source, Markdown only with line numbers, and a separate Reading view. The editor uses the available width with a small inset. Change fonts, indentation, line numbers, default mode, autosave and color scheme under **Settings**. Iris is the neutral gray default. AMOLED and light schemes are available.
- Drag or paste images into a note. Vesper deduplicates the bytes and stores each image in `_images/SHA256-FILENAME.ext`. Drag the resize handle or choose left, center or right. Layout stays in the relative Markdown link. The browser accepts uploads up to 32 MiB.
- Use **Edit tags** for YAML tags. Search by tag or filename, or open the right search panel for literal, shell-style and regular-expression matching. Try `*est` or `{t,l}est.md`. The **?** button opens the pattern guide. Review matches, include other files if needed, then replace one or all. Escape closes search. Ctrl+Z can still undo the replacement while its undo session is available.
- Tabs, bookmarks and pane layout are local to each client. Workspace preferences live in the tracked `config.json`. Large notes open in editable sections of roughly 512 KiB. Use the slider or Ctrl+Alt+Left/Right to navigate. The web limit is 8 MiB of UTF-8 per edited section. Browser shortcuts reserved by the OS or browser also have toolbar, menu or command palette equivalents.
- Right-click a file or directory to open an external terminal. In the browser, **Open in local terminal** calls the installed desktop app and asks for confirmation of an existing local folder. **Copy terminal command** gives you a quoted directory change for an existing server SSH session. The web service exposes no shell.
- **Settings → Backups** manages complete local copies in `_backups/`, excluding Git metadata and the backup tree itself. Automatic backups default to hourly with two days of retention. Expiry runs after a successful automatic backup. Manual and safety copies remain until explicitly deleted. **Verify** checks the snapshot. In the browser, use **Browse backup files** to verify and download one file without changing the workspace. **Restore** creates a safety copy before replacing files. **Restore commit** preserves subsequent history by creating a new commit. Keep an independent off-device backup as well.
- **Settings → Git history** controls automatic commits, manual pushes and optional scheduled pushes. Both backup and push schedules have a minimum interval of one hour. Approve each push destination separately on each machine. A pulled configuration cannot authorize uploads by itself. Desktop runs schedules for the open workspace. The web service checks all workspaces every 30 seconds even when no browser is open. Service state and trashed files live in the data directory's private `.vesper/` folder, outside the repositories.

## Web development and verification

Use Linux with Node.js 24+, npm, Git, CMake 3.22+, a C++20 compiler and Qt 6.5+ Core and Gui development libraries. On Debian 13 install `git cmake make g++ qt6-base-dev qt6-image-formats-plugins` and a suitable Node.js distribution. Create the root `.env` from the example, set the login and point `NOTES_DATA_DIR` at a dedicated, writable absolute directory. For local HTTP, set `NOTES_COOKIE_SECURE=false`. From the repository root run

```sh
cd web
npm ci
npm run build
npm start
```

Visit `http://127.0.0.1:8080`. After TypeScript or CSS edits, run `npm run client` and restart the server. After C++ changes, use `npm run core`. The production service has no npm runtime dependencies.

```sh
# From web/, after building
npm test
npx playwright install chromium
npm run test:browser
node tests/benchmark.mjs
# After building the Docker image
python3 tests/credentials.py vesper-web:local
python3 tests/compose.py  # Temporary mounts, network and credentials
```

The test suites use disposable workspaces and local bare Git remotes. The benchmark creates a roughly 128 MiB active note and 5,000 smaller notes and drives Chromium. Allow space for the input and its atomic replacement. See the [native benchmark](desktop/README.md#observed-linux-performance) for the desktop workload.

## Source map

| Path | Responsibility |
| --- | --- |
| `desktop/` | Qt Widgets app, native installers, tests and shared C++ modules |
| `web/core/` | Small Qt Core/Gui worker using the same storage, Git, backup, search, image and tag implementations |
| `web/server/` | Node HTTP service, sessions, filesystem boundaries, serialized operations and schedules |
| `web/client/` | TypeScript UI and CodeMirror editor, using the desktop font, icons and starter notes |
| `web/tests/` | File, session, Git and browser integration tests and benchmarks |
| `Dockerfile`, `compose.yaml`, `deploy.sh` | Container build, persistent mounts and host deployment |
