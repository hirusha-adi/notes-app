# Working with notes across devices

[Sync with Git](#use-one-repository-at-home-and-away) · [Editing](#editing-and-navigation) · [Recovery](#file-history-and-backups) · [Schedules](#git-schedules)

A workspace is a folder of Markdown files, images and settings. Open it in the [desktop app](desktop.md#workspaces-and-settings) or put a copy in the [web server’s data directory](web.md#prepare-the-workspaces).

## Use one repository at home and away

Open a separate clone of the **same branch** on your computer and on the server. **Pull** and **Push** sit together in the top bar. Automatic commits and pushes are off by default.

1. At home, click **Pull** before editing. Notes autosave to disk. When you finish, click **Push** and confirm the destination. Vesper saves pending edits, stages all eligible changes, commits them if needed and pushes the branch. Wait for confirmation before switching devices.
2. Away from home, sign in to the web app, open that workspace and click **Pull**. Edit your notes and click **Push**.
3. Back home, click **Pull** to reload the files and open tabs.

If a push fails after the commit, the commit remains local. Retry **Push** to send it. Pushing an unchanged workspace creates no empty commit. **Settings → Git history → Commit changes** saves a local commit with a custom message.

If starting from scratch, create a desktop workspace, create an empty private GitHub repository, set its HTTPS or SSH URL under **Git history → Save remote**, then push from desktop. Clone that repository on the server. Avoid independently creating two repositories with different initial commits.

Pull requires a clean working tree and performs a fast-forward only. If either copy has outstanding edits, commit or move them first. If both copies have independent commits, use Git to reconcile the branches in one clone, push, then pull on the other device. Vesper will never force-push or discard a conflicting browser edit. An existing dirty clone initially pauses automatic commits and scheduled pushes for review. Use **Commit changes** or **Push** after reviewing these files to resume enabled schedules.

Both clients preserve the checked-out branch and use Git's ignore rules. A commit includes non-ignored new files, staged and unstaged changes, and deletions across the workspace. Review private files before the first push. Vesper protects `_backups/` from new commits and refuses to push a branch whose history already contains that folder.

See [Git history on desktop](desktop.md#git-history-push-and-pull), [GitHub credentials on the server](web.md#github-credentials) and [Git settings on a phone](screenshots/mobile-git.png).

## Editing and navigation

- Drag a note or folder onto a folder in the **Files** sidebar to move it. Hover over a closed folder to open it. Drop onto a note to move the item into that note’s folder, or onto the **Files** heading or empty space in the list to move it to the workspace root. If the destination already contains that name, the item stays where it is.
- With no text selected, **Ctrl+C** copies the current line and **Ctrl+X** cuts it. **Ctrl+V** pastes that line above the current one, keeping the cursor in its original column. If the line wraps on screen, the shortcut still takes the entire line. In large notes, whole-line copy and cut skip incomplete lines at section boundaries.
- The clients share Live Preview, syntax-highlighted Source, Markdown only with line numbers, and a separate Reading view. The editor uses the available width with a small inset. Change fonts, indentation, line numbers, default mode, autosave and color scheme under **Settings**. Iris is the neutral gray default. AMOLED and light schemes are available.
- **Word Wrap** starts on. Click it beside the view buttons to scroll long lines horizontally in any view. The choice applies to all tabs in the workspace and stays local to the desktop app or the current browser session.
- Drag or paste images into a note. Vesper deduplicates the bytes and stores each image in `_images/SHA256-FILENAME.ext`. Drag the resize handle or choose left, center or right. Layout stays in the relative Markdown link. The browser accepts uploads up to 32 MiB.
- Use **Edit tags** for YAML tags. Search by tag or filename, or open the right search panel for literal, shell-style and regular-expression matching. Try `*est` or `{t,l}est.md`. The **?** button opens the pattern guide. Review matches, include other files if needed, then replace one or all. Escape closes search. Ctrl+Z can still undo the replacement while its undo session is available.
- Tabs, bookmarks and pane layout are local to each client. In the browser these last only for the signed-in tab. Workspace preferences live in the tracked `config.json`. Large notes open in editable sections of roughly 512 KiB. Use the slider or Ctrl+Alt+Left/Right to navigate. The web limit is 8 MiB of UTF-8 per edited section. Browser shortcuts reserved by the OS or browser also have toolbar, menu or command palette equivalents.
- Right-click a file or directory for **Open in terminal**. Desktop launches an external terminal. Docker opens the [container terminal](web.md#container-terminal) in a browser tab. When that feature is disabled, the web menu offers **Open in local terminal** through the installed desktop app and **Copy terminal command** for an existing SSH session.

See the [shortcut reference](desktop.md#shortcuts), [image format](desktop.md#images) and [search patterns](desktop.md#search-and-replace).

## File history and backups

- Right-click a note and choose **File history** to preview and restore a single earlier version. The app keeps prior Markdown in `_backups/.history` in that checkout, separately from full backups and Git. It groups rapid autosaves into five-minute windows. Saving pending edits with **Ctrl+S**, changing tags, replacing text across files and restoring a version create separate checkpoints. Restore verifies the selected copy, rejects a stale current file and keeps the version it replaces. Each file retains up to 50 distinct versions within 256 MiB, always retaining the newest one. Edits made in other programs bypass this history.
- **Settings → Backups** manages complete local copies in `_backups/`, excluding Git metadata and the backup tree itself. Automatic backups default to hourly with two days of retention. Expiry runs after a successful automatic backup. Manual and safety copies remain until explicitly deleted. **Verify** checks the snapshot. In the browser, use **Browse backup files** to verify and download one file without changing the workspace. **Restore** creates a safety copy before replacing files. **Restore commit** preserves subsequent history by creating a new commit. Keep an independent off-device backup as well.

See [file history](desktop.md#file-history) and [backup verification and recovery](desktop.md#backups-and-recovery) for retention, restore behavior and file locations.

## Git schedules

**Settings → Git history** offers separate commit and push schedules, each in whole hours from 1 to 8,760. A scheduled push includes the commit step even with the separate commit schedule off. Both schedules require local opt-in. Upgrading from the old default of automatic commits leaves commits off until you enable a schedule. Previously approved push schedules remain in effect. Desktop runs schedules while the workspace is open. The web service runs them even when no browser is open. Closing either app leaves unsynced edits on disk. Service state and trashed files live in the data directory's private `.vesper/` folder, outside the repositories.
