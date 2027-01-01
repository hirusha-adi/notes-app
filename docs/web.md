# Self-hosting the Vesper web server

[Workspaces](#prepare-the-workspaces) · [Deployment](#configure-and-start) · [Sign-in](#discord-sign-in) · [HTTPS](#https-reverse-proxy) · [Terminal](#container-terminal) · [GitHub](#github-credentials)

The web server gives one account access to all the workspaces in a dedicated data directory. For local development on Linux, see [Run the web app locally](development.md#run-the-web-app-locally). For Docker, run the commands below from the repository root. The examples use the deployment account `userx` on `plzhackme`. Adjust the user and host paths for your machine.

Use a Linux Docker host with Docker Compose, Git and the GitHub CLI. The deployment script selects the container user based on the active Docker daemon. With [rootless Docker](https://docs.docker.com/engine/security/rootless/uid-gid-mapping/), container UID/GID 0 maps to the unprivileged user running the daemon. With a standard rootful daemon, the service uses 1000:1000. Keep the bind mounts and login file owned by `userx`. The service drops all capabilities, enables [no-new-privileges](https://docs.docker.com/reference/cli/docker/container/run/#optional-security-options---security-opt), uses a read-only root filesystem and requests a 1 GiB memory limit. The web app serves local assets and a same-origin API. Public web sign-in requires outbound HTTPS to Discord for one-time code delivery. The notes stay on your server and any Git remote you configure.

## Prepare the workspaces

Create the data directory once with appropriate ownership. On the intended host run the first line with sudo, then run the rest as `userx` (UID 1000). Replace `OWNER/REPO` with your notes repository.

```sh
sudo install -d -m 0700 -o userx -g "$(id -gn userx)" /srv/hirusha-notes-data
gh auth status --hostname github.com
gh repo clone OWNER/REPO /srv/hirusha-notes-data/Personal
```

Each **immediate, non-hidden subdirectory** is a separate workspace. Vesper skips the reserved `_images` and `_backups` folders. Mount the parent directory, keep the app checkout elsewhere and put only trusted workspaces here. Existing standalone clones keep their history and origin. Vesper initializes plain folders as Git repositories and leaves their files unstaged and uncommitted. An empty data directory gets a starter workspace. Use **New workspace** in the browser to add another. If a workspace already exists, skip the clone command.

## Configure and start

If upgrading from the old `notes` service, run `docker compose down` in the old checkout before starting the new service. This keeps both services from writing to the same workspaces. Update the proxy upstream to `http://hirusha-notes-app:8080`.

Run as `userx` in the application checkout. Use the same Docker daemon as your reverse proxy. Check that the external network `intranet_1` exists on that daemon. If setting up a new host, create the network with `docker network create intranet_1` and attach the proxy to it.

```sh
docker network inspect intranet_1 --format '{{.Name}}'
cp -n .env.example .env
chmod 600 .env
```

### Configure the login and proxy

Edit `.env` before deploying. Docker and non-loopback servers require a Discord webhook, an exact HTTPS origin, Secure cookies and a password of at least 15 characters excluding outer whitespace. Keep one instance per data volume. The web login grants full access to every workspace in the volume, including Git operations and backup deletion.

1. Set `NOTES_USERNAME`, a unique random `NOTES_PASSWORD` from a password manager, `NOTES_PUBLIC_ORIGIN=https://notes.example.org` using your real hostname and port, and `NOTES_COOKIE_SECURE=true`. Use single quotes around literal values containing `$` or `#`. Keep the origin free of paths, query strings and credentials. Use a dedicated hostname.
2. Create a **private Discord text channel**. Restrict visibility to yourself and check permissions for administrators and bots. In **Server Settings → Integrations → Webhooks**, create a [Discord webhook](https://support.discord.com/hc/en-us/articles/228383668-Intro-to-Webhooks) for that channel. Copy the full URL and paste it into `NOTES_DISCORD_WEBHOOK_URL` in `.env`. Use the standard `https://discord.com/api/webhooks/…` URL with no query string.
3. Set `NOTES_DATA_DIR` to the parent directory you prepared. Configure the [HTTPS proxy](#https-reverse-proxy) and [GitHub credentials](#github-credentials), including `NOTES_GH_DIR`. Both host directories must exist before Compose starts.

### Start the service

```sh
./deploy.sh
```

Add `--keyring` if your GitHub CLI uses the operating system credential store. Test sign-in and sign-out over HTTPS before allowing public traffic.

If `vesper-web:local` has already built successfully and only Compose or login settings have changed, use `./deploy.sh --no-build`. Both commands detect rootless Docker. If running Compose directly **on a rootless daemon**, use `NOTES_CONTAINER_USER=0:0 docker compose up -d --no-build --wait`. The script handles that option for you.

## Discord sign-in

[View the sign-in screen](screenshots/login.png)

Enter your username and password. After checking both, the server sends a random six-digit numeric code to your Discord channel and [waits for delivery confirmation](https://docs.discord.com/developers/resources/webhook#execute-webhook). Enter the code in the same tab, including any leading zeros. Only a successful verification creates a session. The message contains the code and a brief warning. No usernames, passwords, note contents or workspace names are sent to Discord.

- A code expires **three minutes after confirmed delivery** or immediately on successful use. Five incorrect submissions invalidate it. Closing the tab loses access to the pending challenge. Use **Back** to start a new sign-in. Different devices can sign in at the same time. Each request gets its own code and expiry, even from the same IP. To limit webhook traffic, the server allows five delivery requests in a rolling minute after password verification.
- Expiry invalidates the code on the server. Messages may remain in Discord history and notifications. Anyone who can read the channel can see the code. Protect your Discord account and hide notification previews on shared devices. Codes can be phished. See [OWASP’s MFA guidance](https://cheatsheetseries.owasp.org/cheatsheets/Multifactor_Authentication_Cheat_Sheet.html).
- If delivery fails, the app stays locked. Check the channel, webhook and outbound HTTPS access. If the URL was exposed or the channel is no longer accessible, delete the old webhook, configure a replacement in `.env` and recreate the container. If you receive an unexpected code, change the Vesper password and recreate the container to invalidate existing sessions.

Compose mounts the login file as a [file secret](https://docs.docker.com/compose/how-tos/use-secrets/). The file contains the password and Discord webhook URL in plaintext. Keep it mode 0600 and outside the data directory. Keep the Git credentials outside it as well. Workspace backups can contain hidden and Git-ignored files. Maintain a separate protected backup the web service cannot change. To rotate credentials, edit `.env` and recreate the container with `./deploy.sh --no-build` (add `--keyring` if appropriate). This invalidates all server sessions.

## HTTPS reverse proxy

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

## Session behavior

The server enforces [idle and absolute timeouts](https://cheatsheetseries.owasp.org/cheatsheets/Session_Management_Cheat_Sheet.html). The idle limit defaults to 15 minutes and accepts `NOTES_IDLE_MINUTES` from 2 to 720. Every session ends after 12 hours. Sign out via the workspace menu. Open tabs lock, and browser navigation state is cleared. If revocation fails, keep the tab open and use **Retry sign-out** once connected. The server cookie may remain valid until revocation or expiry. If a save failed, sign back in to recover edits in that tab before closing or reloading it. Avoid shared browser profiles and lock the operating system when stepping away.

## Container terminal

In Docker, right-click a folder or file and choose **Open in terminal**. A separate browser tab shows the starting folder under `/data`. Files use their parent directory and empty space in the tree uses the workspace root. **Settings → Backups** also offers the terminal for a backup folder.

Every new shell requires an active notes session and a fresh entry of your password. Only the initial sign-in sends a Discord code. **Disconnect**, closing the tab, signing out or session expiry ends the shell and its jobs. Up to three terminals can run at once.

- The terminal uses the container's existing `/bin/sh` and tools. It needs no SSH daemon, Docker socket or additional port. Use the app's Git controls for push and pull. The shell has no network access or direct read access to the login and GitHub credential mounts.
- **Use this only for a trusted personal account.** The shell can edit or delete files throughout the selected workspace, including `.git` and `_backups`. Automatic commits and pushes can include your changes. Keep a separate backup outside the service. The shell shares the container's resource limits and can still see some filesystem metadata outside the workspace.
- The Docker host needs [Landlock ABI 2 or later](https://man7.org/linux/man-pages/man7/landlock.7.html) and [seccomp filtering](https://man7.org/linux/man-pages/man2/seccomp.2.html). Debian 12 with Linux 6.1 is supported. On ABI 2, seccomp blocks the path-based `truncate` syscall and requires write access for truncating opens. Ordinary shell redirection works. ABI 3 and newer mediate [file truncation](https://docs.kernel.org/userspace-api/landlock.html#truncating-files) directly. If isolation fails, the shell stays closed and the editor continues working.
- Rebuild once with `./deploy.sh`. The terminal defaults to enabled in Docker. To disable it, set `NOTES_CONTAINER_TERMINAL=false` in `.env` and run `./deploy.sh --no-build`. Retain `--keyring` if you use it. The standalone Node server never launches a host shell.

## GitHub credentials

**Limit access for a public deployment.** Set `NOTES_GITHUB_REPOSITORIES=OWNER/REPO` in `.env`, with comma-separated entries for multiple repositories. This policy applies to remote changes, pulls and manual and scheduled pushes across all workspaces. Leaving it blank permits any GitHub destination available to the supplied credential. The policy does not reduce the token's own privileges.

Prefer a [fine-grained GitHub token](https://docs.github.com/en/authentication/keeping-your-account-and-data-secure/managing-your-personal-access-tokens) scoped to just the private notes repositories with **Contents** read/write for pushing. Set `NOTES_GH_DIR` to a separate mode-0700 directory outside the workspaces containing only a mode-0600 file named `vesper-keyring-token` with that token. Deploy without `--keyring` for this setup.

The default deployment mounts `/home/userx/.config/gh` read-only. If your GitHub CLI uses file-backed authentication, `./deploy.sh` uses the active GitHub account there. Override `NOTES_GH_DIR` if needed. The helper makes a temporary copy of `hosts.yml` for CLI compatibility, answers credential requests only for HTTPS on github.com and leaves the host login untouched.

[GitHub CLI can use an OS credential store](https://cli.github.com/manual/gh_auth_login). If the account uses a keyring, run **`./deploy.sh --keyring`** as the signed-in user. It exports only the active github.com token to a private file in that user's runtime directory and mounts the directory read-only. Rerun that command after a token change or when the runtime directory is recreated, including after a reboot. The container can use this credential with the same GitHub access as that login. Only run trusted builds. No home-directory, SSH key or Docker socket mount is required.

The web service accepts github.com HTTPS and standard GitHub SSH origins. For SSH-style GitHub origins it transfers over authenticated HTTPS while keeping the original URL in Git. Desktop also supports its local Git credentials, SSH agents and local bare repositories. Linked worktrees, nested repositories and advanced Git settings may require the Git CLI. To run locally without GitHub, point `NOTES_GH_DIR` at an empty readable directory and leave push disabled.

## Check or stop the server

Inspect the deployment with `docker compose ps`, `docker compose logs --tail=100 hirusha-notes-app` and `docker compose exec -T hirusha-notes-app node -e "fetch('http://127.0.0.1:8080/healthz').then(r=>console.log(r.status))"`. Stop it with `docker compose down`. The bind-mounted repositories and backups remain on the host.
