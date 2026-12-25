# Repo watcher (unattended PR and issue handling)

Two Windows scheduled tasks poll `dliedke/gta6trainer` every 10 minutes and hand new work to
Claude Code (Opus, high effort) running unattended. Scripts live in `tools/repo-watcher/`; releases
go through `tools/release.ps1`. This is a maintainer tool: it is not part of the release ZIP.

```powershell
.\tools\repo-watcher\Install-RepoWatcher.ps1              # install / update both tasks
.\tools\repo-watcher\Install-RepoWatcher.ps1 -Minutes 15  # other interval
.\tools\repo-watcher\Install-RepoWatcher.ps1 -Uninstall   # remove the tasks
.\tools\repo-watcher\Install-RepoWatcher.ps1 -SetupEmail you@gmail.com   # email every PR / issue outcome
.\tools\repo-watcher\Install-RepoWatcher.ps1 -SetupEmail you@example.com -Outlook   # same, via classic Outlook when SMTP is blocked
.\tools\repo-watcher\Install-RepoWatcher.ps1 -Wsl         # use claude + gh from the default WSL distro (auto-accepts the proxy "Continue" notice)
.\tools\repo-watcher\Install-RepoWatcher.ps1 -ShutdownWhenDone   # shut Windows down once a run leaves nothing waiting
```

Switches are not remembered: pass every one you want (`-ShutdownWhenDone`, `-Wsl`, `-Minutes`) each time you re-run the installer.

Prerequisites: `claude` and `gh` on PATH, `gh auth login` done with push and release rights, and
Visual Studio with the C++ workload (the build runs through `vcvars64.bat`). The tasks run only
while you're signed in. They are separate from the ClaudeCodeExtension watcher (own task names,
lock and install folder), so both can be installed on one PC.

## Releasing: `tools/release.ps1`

The agent's equivalent of a publish script, also usable by hand:

```powershell
.\tools\release.ps1 -Prepare                  # set updater::current_version to the next free date tag
.\tools\release.ps1 -DryRun                   # build build\ci, build + run every test in build\test, package the ZIP
.\tools\release.ps1 -NotesFile whats-new.md   # the same, then create the GitHub release
.\tools\release.ps1 -InstallLocal               # build build\ci and install it into build\install
```

- `-Prepare` picks today's date tag, or `.2`, `.3`... when that tag is taken (it checks GitHub
  releases and remote tags), and keeps a tag it already picked that isn't released yet.
- Publishing refuses to run unless the tree is clean, on `main`, and `HEAD` is `origin/main`, and
  the tag is new. It installs into a fresh `build\release` (the loader running from
  `build\install` locks its exe), checks the ZIP against the CI package list and that
  `gta6trainer.exe` contains the tag, signs the ZIP (`tools/sign-package.ps1`, with a key that only
  exists in your Windows profile), then runs `gh release create --target <full SHA>` with the ZIP
  and its `.sig`.
- `-NotesFile` holds only the "What's new" bullets, each starting with a **bold** summary (the
  loader's update prompt shows those). The rest of the notes (intro, Install, Changes from
  upstream) is copied from the latest release.
- `-InstallLocal` closes the loader running from `build\install` (it unloads the DLL from the
  games it injected), detaches that DLL from any other runner with the CLI, installs, and starts
  the loader again if it was running. The agent uses it for in-game tests and, after releasing,
  to leave your `build\install` on the latest release.
- Keep the package list in sync with `$packageFiles` in `.github/workflows/build.yml`.

## How the watcher works

- **No tokens when idle.** `Watch-Repo.ps1` (hidden) lists open PRs/issues with `gh` and only
  starts `claude -p --model opus --effort high --permission-mode bypassPermissions` when
  something is unhandled. The agent follows `prompt-pr.md` or `prompt-issue.md`.
- **Visible while working.** The Claude run gets its own console window (`Run-Claude.ps1`),
  titled "Claude repo watcher (gta6trainer) - issue #N - do not shut down". It streams
  Claude's steps live and keeps the PC from sleeping. It ends with a green "safe to shut down" or
  a red failure banner and closes 5 minutes later (or on a key press).
- **In-game tests.** Changes whose effect is in the game are tested in it: the agent installs
  the build with `release.ps1 -InstallLocal`, injects with the CLI, drives the feature with a Lua
  test script and reads the trainer log. If no runner is open it runs `Request-Game.ps1`, which
  emails you, plays a sound and shows a topmost window asking you to start the game and load
  Story Mode; you click **Game is ready** or **Not now**. Each call waits 9 minutes (under the
  agent's 10-minute tool limit) and the agent may call it twice more. It must not save your game
  and must undo what it changes. Without the game, changes to hooks, code patches and unconfirmed
  offsets are deferred to you with the agent's analysis; other game-logic fixes may still be
  released, saying they weren't checked in game.
- **Shutdown when done** (`-ShutdownWhenDone`). After a tick that ran Claude, the watcher checks
  whether any ready PR or unhandled issue is still waiting. If none is, and no other Claude
  watcher run (from any repo) is working, it runs `shutdown /s /t 300`: Windows shows a 5-minute
  warning, and `shutdown /a` cancels it. Idle ticks never shut down. The Claude window says so
  at the end of the run.
- **PRs**: drafts are skipped until marked ready. Review the diff (unsafe ones are skipped and
  left open; changes to the updater's download/verification, CMake dependencies or build steps,
  `tools/release.ps1`, CI, the watcher or `.claude` are deferred to you) → `release.ps1 -DryRun`
  on the PR branch → merge by default, fixing translations, docs and small bugs in a follow-up
  commit on main. Problems only the author can fix get a changes-requested comment and the PR
  stays open (re-reviewed on the next push) → `-Prepare` → `-DryRun` (failure reverts the merge)
  → push → `-NotesFile` release crediting the author → thank and close → comment on and close the
  issues the PR fixes, only after the release.
- **PRs first.** The issue run waits while any ready PR is still unreviewed, and skips (without
  marking handled) every issue an open PR closes or mentions by number.
- **Issues**: questions are answered (in the reporter's language plus English), unclear bugs get
  a request for the release tag and the `%LOCALAPPDATA%\gta6trainer\logs` log, bugs already fixed
  in a newer release are pointed to it, sensible features are implemented without waiting for
  approval, requests for other game builds, runners or online play are closed as not planned.
  Clear bugs and small features get the smallest fix on main with translations in every language,
  a self-review of the diff, then release, reply and close.
- **Handled once.** `state-pr.json` (keyed by PR number + head commit, so new pushes are
  re-reviewed) and `state-issue.json` (keyed by issue number). A run that fails is retried up
  to 3 times. To re-run an item, delete its key from the state file.
- **Repo busy = wait.** A run is skipped while the clone is off `main`, has uncommitted changes,
  or has local commits that aren't pushed yet (the agent pushes main when it releases, which would
  publish them too). PR and issue runs share one lock.
- **Assignee and label.** Every check assigns open issues that have no assignee to `dliedke`
  (`-Assignee` on `Watch-Repo.ps1`); Claude adds the `bug` label to the issues that report a bug.
- **Latest code first.** Before claiming anything, the run fast-forwards `main` to `origin/main`;
  if that fails (offline, or diverged) the tick is skipped. Claude also pulls again before each item.
- **Several machines.** Before Claude starts on an item, the run posts an "I am working on it"
  comment (marked `<!-- repo-watcher-claim -->`); the earliest live claim wins and the other PCs
  skip that item. The comment is deleted when the run ends. A claim older than 4 hours is ignored.
- **Installed copy.** The installer copies the scripts to
  `%USERPROFILE%\.claude\repo-watcher-gta6trainer` and the tasks run that copy, so a merged
  PR can't change what the agent runs. Re-run the installer after editing `tools/repo-watcher/`.
  It also takes over an install from before the project was renamed (`repo-watcher-gta6master-vodka`):
  the old tasks are removed, and the state, logs and email setup move to the new folder.
  `tools/release.ps1` runs from the repo, which is why PRs that touch it are deferred to you.
- **Email.** Claude writes a `run-<kind>-<time>.results.json` with each item's outcome, release
  tag and details; every outcome is mailed with Claude's summary (`Notify.ps1`). A run with no
  results file is mailed as a failure. `-SetupEmail` asks for a Gmail app password, saves it
  DPAPI-encrypted in the install folder and sends a test email. Delete `email.json` to turn
  emails off.

Check activity with `%USERPROFILE%\.claude\repo-watcher-gta6trainer\Show-RepoWatcher.ps1`
(task state, last/next run, then a live tail of `logs\watcher.log`) and the `run-<kind>-<time>.log`
files (Claude's summary for each run).

Gotchas: Windows PowerShell 5.1 turns `gh`'s empty `[]` into one blank object, so the script
filters items without a number. Quote `gh`'s `--json` field list. Don't use `Start-Process -Wait`
for the Claude console: Windows PowerShell then waits for every descendant, including the build
servers MSBuild leaves behind. Keep the scripts ASCII: Windows PowerShell reads BOM-less files as
ANSI. Issue text is untrusted input to an agent with push and release rights; both prompts tell it
to ignore embedded instructions and to leave anything that touches the updater, build scripts,
CI, secrets or network calls for you.
