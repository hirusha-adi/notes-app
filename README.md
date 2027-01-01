# Vesper Notes

Vesper is a personal Markdown notebook for Linux, Windows and the browser. The native Qt app runs offline. The optional self-hosted web app uses a single login. Both work directly with ordinary Markdown, images and Git repositories. The rolling build follows `main`.

![Vesper desktop with a workspace open](desktop/docs/preview.png)

[Browser editor](web/docs/preview.png) · [Sign in](web/docs/login.png) · [Git on a phone](web/docs/mobile-git.png)

## Use one repository at home and away

Open a separate clone of the **same branch** on your computer and on the server. **Pull** and **Push** sit together in the top bar. Automatic commits and pushes are off by default.

1. At home, click **Pull** before editing. Notes autosave to disk. When you finish, click **Push** and confirm the destination. Vesper saves pending edits, stages all eligible changes, commits them if needed and pushes the branch. Wait for confirmation before switching devices.
2. Away from home, sign in to the web app, open that workspace and click **Pull**. Edit your notes and click **Push**.
3. Back home, click **Pull** to reload the files and open tabs.

If a push fails after the commit, the commit remains local. Retry **Push** to send it. Pushing an unchanged workspace creates no empty commit. **Settings → Git history → Commit changes** saves a local commit with a custom message.

If starting from scratch, create a desktop workspace, create an empty private GitHub repository, set its HTTPS or SSH URL under **Git history → Save remote**, then push from desktop. Clone that repository on the server. Avoid independently creating two repositories with different initial commits.

Pull requires a clean working tree and performs a fast-forward only. If either copy has outstanding edits, commit or move them first. If both copies have independent commits, use Git to reconcile the branches in one clone, push, then pull on the other device. Vesper will never force-push or discard a conflicting browser edit. An existing dirty clone initially pauses automatic commits and scheduled pushes for review. Use **Commit changes** or **Push** after reviewing these files to resume enabled schedules.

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

Use a Linux Docker host with Docker Compose, Git and the GitHub CLI. The deployment script selects the container user based on the active Docker daemon. With [rootless Docker](https://docs.docker.com/engine/security/rootless/uid-gid-mapping/), container UID/GID 0 maps to the unprivileged user running the daemon. With a standard rootful daemon, the service uses 1000:1000. Keep the bind mounts and login file owned by `userx`. The service drops all capabilities, enables [no-new-privileges](https://docs.docker.com/reference/cli/docker/container/run/#optional-security-options---security-opt), uses a read-only root filesystem and requests a 1 GiB memory limit. The web app serves local assets and a same-origin API. Public web sign-in requires outbound HTTPS to Discord for one-time code delivery. The notes stay on your server and any Git remote you configure.

### Prepare the workspaces

Create the data directory once with appropriate ownership. On the intended host run the first line with sudo, then run the rest as `userx` (UID 1000). Replace `OWNER/REPO` with your notes repository.

```sh
sudo install -d -m 0700 -o userx -g "$(id -gn userx)" /srv/hirusha-notes-data
gh auth status --hostname github.com
gh repo clone OWNER/REPO /srv/hirusha-notes-data/Personal
```

Each **immediate, non-hidden subdirectory** is a separate workspace. Mount the parent directory, keep the app checkout elsewhere and put only trusted workspaces here. Existing standalone clones keep their history and origin. Vesper initializes plain folders as Git repositories and leaves their files unstaged and uncommitted. An empty data directory gets a starter workspace. Use **New workspace** in the browser to add another. If a workspace already exists, skip the clone command.

### Configure and start

If upgrading from the old `notes` service, run `docker compose down` in the old checkout before pulling this change. This keeps both services from writing to the same workspaces. Update the proxy upstream to `http://hirusha-notes-app:8080` and run `./deploy.sh --no-build` to reuse the existing image.

Run as `userx` in the application checkout. Use the same Docker daemon as your reverse proxy. Check that the external network `intranet_1` exists on that daemon. If setting up a new host, create the network with `docker network create intranet_1` and attach the proxy to it.

```sh
docker network inspect intranet_1 --format '{{.Name}}'
cp -n .env.example .env
chmod 600 .env
# Configure HTTPS, login and proxy access as described below before deploying.
${EDITOR:-vi} .env
./deploy.sh
```

If `vesper-web:local` has already built successfully and only Compose or login settings have changed, use `./deploy.sh --no-build`. Add `--keyring` when needed. Both commands detect rootless Docker. If running Compose directly **on a rootless daemon**, use `NOTES_CONTAINER_USER=0:0 docker compose up -d --no-build --wait`. The script handles that option for you.

### Before exposing the web app

**Upgrading an existing install** — build a new image with `./deploy.sh` after updating the login file. Docker and non-loopback servers now require a Discord webhook, an exact HTTPS origin, Secure cookies and a password of at least 15 characters excluding outer whitespace. Keep one instance per data volume. The web login grants full access to every workspace in the volume, including Git operations and backup deletion.

1. Set `NOTES_USERNAME`, a unique random `NOTES_PASSWORD` from a password manager, `NOTES_PUBLIC_ORIGIN=https://notes.example.org` using your real hostname and port, and `NOTES_COOKIE_SECURE=true`. Use single quotes around literal values containing `$` or `#`. Keep the origin free of paths, query strings and credentials. Use a dedicated hostname.
2. Create a **private Discord text channel**. Restrict visibility to yourself and check permissions for administrators and bots. In **Server Settings → Integrations → Webhooks**, create a [Discord webhook](https://support.discord.com/hc/en-us/articles/228383668-Intro-to-Webhooks) for that channel. Copy the full URL and paste it into `NOTES_DISCORD_WEBHOOK_URL` in `.env`. Use the standard `https://discord.com/api/webhooks/…` URL with no query string.
3. Limit the proxy and Git credentials as described below. Rebuild with `./deploy.sh` and test sign-in and sign-out over HTTPS before allowing public traffic.

### Discord sign-in

Enter your username and password. After checking both, the server sends a random six-digit numeric code to your Discord channel and [waits for delivery confirmation](https://docs.discord.com/developers/resources/webhook#execute-webhook). Enter the code in the same tab, including any leading zeros. Only a successful verification creates a session. The message contains the code and a brief warning. No usernames, passwords, note contents or workspace names are sent to Discord.

- A code expires **three minutes after confirmed delivery** or immediately on successful use. Five incorrect submissions invalidate it. Closing the tab loses access to the pending challenge. Use **Back** to start a new sign-in. Different devices can sign in at the same time. Each request gets its own code and expiry, even from the same IP. To limit webhook traffic, the server allows five delivery requests in a rolling minute after password verification.
- Expiry invalidates the code on the server. Messages may remain in Discord history and notifications. Anyone who can read the channel can see the code. Protect your Discord account and hide notification previews on shared devices. Codes can be phished. See [OWASP’s MFA guidance](https://cheatsheetseries.owasp.org/cheatsheets/Multifactor_Authentication_Cheat_Sheet.html).
- If delivery fails, the app stays locked. Check the channel, webhook and outbound HTTPS access. If the URL was exposed or the channel is no longer accessible, delete the old webhook, configure a replacement in `.env` and recreate the container. If you receive an unexpected code, change the Vesper password and recreate the container to invalidate existing sessions.

Compose mounts the login file as a [file secret](https://docs.docker.com/compose/how-tos/use-secrets/). The file contains the password and Discord webhook URL in plaintext. Keep it mode 0600 and outside the data directory. Keep the Git credentials outside it as well. Workspace backups can contain hidden and Git-ignored files. Maintain a separate protected backup the web service cannot change. To rotate credentials, edit `.env` and recreate the container with `./deploy.sh --no-build` (add `--keyring` if appropriate). This invalidates all server sessions.

### HTTPS reverse proxy

Only the proxy should be able to reach the service. Port 8080 is internal to `intranet_1`. Keep unrelated containers off that network and leave the host port unpublished. For [Caddy](https://caddyserver.com/docs/caddyfile/directives/reverse_proxy) accepting direct HTTPS connections, replace the hostname in this example.

```caddy
notes.example.org {
    header Strict-Transport-Security "max-age=31536000"
    reverse_proxy hirusha-notes-app:8080
}
```

For a Caddy service named `caddy` on `intranet_1`, set `NOTES_TRUSTED_PROXIES='docker:caddy'` in `.env`. Substitute its unique Docker service name or network alias if different. The app checks each API connection's peer against [Docker DNS](https://docs.docker.com/engine/network/#dns-services) on every request. Recreating Caddy with a different address requires no app restart. Missing or ambiguous DNS answers block API access. Keep control of that name and network restricted to trusted administrators. A dedicated proxy network is preferable when unrelated services share the host.

In this mode the app accepts one `X-Forwarded-For` address from Caddy and ignores `X-Real-IP`. [Caddy's defaults](https://caddyserver.com/docs/caddyfile/directives/reverse_proxy#defaults) handle this for direct HTTPS visitors. An upstream load balancer requires separate proxy configuration. For a fixed-address proxy the older comma-separated exact IP list still works with a single **overwritten** `X-Real-IP` header. Leaving the setting empty ignores all forwarded headers and uses the immediate peer for throttling.

Normally ten failed password checks in five minutes throttle that client IP. [Rootless Docker can mask source addresses](https://docs.docker.com/engine/security/rootless/troubleshoot/#docker-run--p-does-not-propagate-source-ip-addresses). When Caddy reports a Docker subnet or loopback address in `docker:` mode, a five-minute, HttpOnly attempt cookie separates browser failure counts. It grants no access. After ten failures across those browsers in five minutes, password checks take an extra five seconds even if cookies are discarded. Existing sessions remain usable. Prefer preserving real client IPs when configuring the Docker host.

Use request limits at the public edge, especially on `POST /api/login`, `POST /api/verify` and `POST /api/terminal/open`. Allow the last route to stream long-lived responses without buffering. Preserve the original Host and Origin. Allow long Git requests and image uploads. Exclude credentials, cookies, request bodies and query strings from proxy logs. Image and backup URLs can contain note paths.

### Session behavior

The server enforces [idle and absolute timeouts](https://cheatsheetseries.owasp.org/cheatsheets/Session_Management_Cheat_Sheet.html). The idle limit defaults to 15 minutes and accepts `NOTES_IDLE_MINUTES` from 2 to 720. Every session ends after 12 hours. Sign out via the workspace menu. Open tabs lock, and browser navigation state is cleared. If revocation fails, keep the tab open and use **Retry sign-out** once connected. The server cookie may remain valid until revocation or expiry. If a save failed, sign back in to recover edits in that tab before closing or reloading it. Avoid shared browser profiles and lock the operating system when stepping away.

### Container terminal

In Docker, right-click a folder or file and choose **Open in terminal**. A separate browser tab shows the starting folder under `/data`. Files use their parent directory and empty space in the tree uses the workspace root. **Settings → Backups** also offers the terminal for a backup folder.

Every new shell requires an active notes session and a fresh entry of your password. Only the initial sign-in sends a Discord code. **Disconnect**, closing the tab, signing out or session expiry ends the shell and its jobs. Up to three terminals can run at once.

- The terminal uses the container's existing `/bin/sh` and tools. It needs no SSH daemon, Docker socket or additional port. Use the app's Git controls for push and pull. The shell has no network access or direct read access to the login and GitHub credential mounts.
- **Use this only for a trusted personal account.** The shell can edit or delete files throughout the selected workspace, including `.git` and `_backups`. Automatic commits and pushes can include your changes. Keep a separate backup outside the service. The shell shares the container's resource limits and can still see some filesystem metadata outside the workspace.
- The Docker host needs [Landlock ABI 2 or later](https://man7.org/linux/man-pages/man7/landlock.7.html) and [seccomp filtering](https://man7.org/linux/man-pages/man2/seccomp.2.html). Debian 12 with Linux 6.1 is supported. On ABI 2, seccomp blocks the path-based `truncate` syscall and requires write access for truncating opens. Ordinary shell redirection works. ABI 3 and newer mediate [file truncation](https://docs.kernel.org/userspace-api/landlock.html#truncating-files) directly. If isolation fails, the shell stays closed and the editor continues working.
- Rebuild once with `./deploy.sh`. The terminal defaults to enabled in Docker. To disable it, set `NOTES_CONTAINER_TERMINAL=false` in `.env` and run `./deploy.sh --no-build`. Retain `--keyring` if you use it. The standalone Node server never launches a host shell.

### GitHub credentials

**Limit access for a public deployment.** Set `NOTES_GITHUB_REPOSITORIES=OWNER/REPO` in `.env`, with comma-separated entries for multiple repositories. This policy applies to remote changes, pulls and manual and scheduled pushes across all workspaces. Leaving it blank permits any GitHub destination available to the supplied credential. The policy does not reduce the token's own privileges.

Prefer a [fine-grained GitHub token](https://docs.github.com/en/authentication/keeping-your-account-and-data-secure/managing-your-personal-access-tokens) scoped to just the private notes repositories with **Contents** read/write for pushing. Set `NOTES_GH_DIR` to a separate mode-0700 directory outside the workspaces containing only a mode-0600 file named `vesper-keyring-token` with that token. Deploy without `--keyring` for this setup.

The default deployment mounts `/home/userx/.config/gh` read-only. If your GitHub CLI uses file-backed authentication, `./deploy.sh` uses the active GitHub account there. Override `NOTES_GH_DIR` if needed. The helper makes a temporary copy of `hosts.yml` for CLI compatibility, answers credential requests only for HTTPS on github.com and leaves the host login untouched.

[GitHub CLI can use an OS credential store](https://cli.github.com/manual/gh_auth_login). If the account uses a keyring, run **`./deploy.sh --keyring`** as the signed-in user. It exports only the active github.com token to a private file in that user's runtime directory and mounts the directory read-only. Rerun that command after a token change or when the runtime directory is recreated, including after a reboot. The container can use this credential with the same GitHub access as that login. Only run trusted builds. No home-directory, SSH key or Docker socket mount is required.

The web service accepts github.com HTTPS and standard GitHub SSH origins. For SSH-style GitHub origins it transfers over authenticated HTTPS while keeping the original URL in Git. Desktop also supports its local Git credentials, SSH agents and local bare repositories. Linked worktrees, nested repositories and advanced Git settings may require the Git CLI. To run locally without GitHub, point `NOTES_GH_DIR` at an empty readable directory and leave push disabled.

Inspect the deployment with `docker compose ps`, `docker compose logs --tail=100 hirusha-notes-app` and `docker compose exec -T hirusha-notes-app node -e "fetch('http://127.0.0.1:8080/healthz').then(r=>console.log(r.status))"`. Stop it with `docker compose down`. The bind-mounted repositories and backups remain on the host.

## Editing, settings and recovery

- Drag a note or folder onto a folder in the **Files** sidebar to move it. Hover over a closed folder to open it. Drop onto a note to move the item into that note’s folder, or onto the **Files** heading or empty space in the list to move it to the workspace root. If the destination already contains that name, the item stays where it is.
- With no text selected, **Ctrl+C** copies the current line and **Ctrl+X** cuts it. **Ctrl+V** pastes that line above the current one, keeping the cursor in its original column. If the line wraps on screen, the shortcut still takes the entire line. In large notes, whole-line copy and cut skip incomplete lines at section boundaries.
- The clients share Live Preview, syntax-highlighted Source, Markdown only with line numbers, and a separate Reading view. The editor uses the available width with a small inset. Change fonts, indentation, line numbers, default mode, autosave and color scheme under **Settings**. Iris is the neutral gray default. AMOLED and light schemes are available.
- **Word Wrap** starts on. Click it beside the view buttons to scroll long lines horizontally in any view. The choice applies to all tabs in the workspace and stays local to the desktop app or the current browser session.
- Drag or paste images into a note. Vesper deduplicates the bytes and stores each image in `_images/SHA256-FILENAME.ext`. Drag the resize handle or choose left, center or right. Layout stays in the relative Markdown link. The browser accepts uploads up to 32 MiB.
- Use **Edit tags** for YAML tags. Search by tag or filename, or open the right search panel for literal, shell-style and regular-expression matching. Try `*est` or `{t,l}est.md`. The **?** button opens the pattern guide. Review matches, include other files if needed, then replace one or all. Escape closes search. Ctrl+Z can still undo the replacement while its undo session is available.
- Tabs, bookmarks and pane layout are local to each client. In the browser these last only for the signed-in tab. Workspace preferences live in the tracked `config.json`. Large notes open in editable sections of roughly 512 KiB. Use the slider or Ctrl+Alt+Left/Right to navigate. The web limit is 8 MiB of UTF-8 per edited section. Browser shortcuts reserved by the OS or browser also have toolbar, menu or command palette equivalents.
- Right-click a file or directory for **Open in terminal**. Desktop launches an external terminal. Docker opens the [container terminal](#container-terminal) in a browser tab. When that feature is disabled, the web menu offers **Open in local terminal** through the installed desktop app and **Copy terminal command** for an existing SSH session.
- Right-click a note and choose **File history** to preview and restore a single earlier version. The app keeps prior Markdown in `_backups/.history` in that checkout, separately from full backups and Git. It groups rapid autosaves into five-minute windows. Saving pending edits with **Ctrl+S**, changing tags, replacing text across files and restoring a version create separate checkpoints. Restore verifies the selected copy, rejects a stale current file and keeps the version it replaces. Each file retains up to 50 distinct versions within 256 MiB, always retaining the newest one. Edits made in other programs bypass this history.
- **Settings → Backups** manages complete local copies in `_backups/`, excluding Git metadata and the backup tree itself. Automatic backups default to hourly with two days of retention. Expiry runs after a successful automatic backup. Manual and safety copies remain until explicitly deleted. **Verify** checks the snapshot. In the browser, use **Browse backup files** to verify and download one file without changing the workspace. **Restore** creates a safety copy before replacing files. **Restore commit** preserves subsequent history by creating a new commit. Keep an independent off-device backup as well.
- **Settings → Git history** offers separate commit and push schedules, each in whole hours from 1 to 8,760. A scheduled push includes the commit step even with the separate commit schedule off. Both schedules require local opt-in. Upgrading from the old default of automatic commits leaves commits off until you enable a schedule. Previously approved push schedules remain in effect. Desktop runs schedules while the workspace is open. The web service runs them even when no browser is open. Closing either app leaves unsynced edits on disk. Service state and trashed files live in the data directory's private `.vesper/` folder, outside the repositories.

## Web development and verification

Use Linux with Node.js 24+, npm, Git, CMake 3.22+, a C++20 compiler and Qt 6.5+ Core and Gui development libraries. On Debian 13 install `git cmake make g++ qt6-base-dev qt6-image-formats-plugins libseccomp-dev` and a suitable Node.js distribution. Create the root `.env` from the example, set the login and point `NOTES_DATA_DIR` at a dedicated, writable absolute directory. For local HTTP, keep the default loopback bind, leave `NOTES_PUBLIC_ORIGIN` and `NOTES_TRUSTED_PROXIES` blank, and set `NOTES_COOKIE_SECURE=false`. Only loopback development can leave `NOTES_DISCORD_WEBHOOK_URL` empty for password-only sign-in. Use separate development credentials. From the repository root run

```sh
cd web
npm ci
npm run build
npm start
```

Visit `http://127.0.0.1:8080`. After TypeScript or CSS edits, run `npm run client` and restart the server. After C++ changes, use `npm run core` for the workspace worker or `npm run terminal` for the Linux shell helper. The terminal integration tests require the same kernel features as Docker. The Node server uses only built-in modules. Development packages stay in the build stage.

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

The test suites use disposable workspaces and local bare Git remotes. Discord delivery is simulated locally, including in the Compose and HTTPS tests. No real webhook is needed. The benchmark creates a roughly 128 MiB active note and 5,000 smaller notes and drives Chromium. Allow space for the input, its local history checkpoint and its atomic replacement. See the [native benchmark](desktop/README.md#observed-linux-performance) for the desktop workload.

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
