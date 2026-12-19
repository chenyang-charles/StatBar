# StatBar maintainer workflow

For maintainer work on `chenyang-charles/StatBar`, sync each completed change set to GitHub and publish a new GitHub Release, including for documentation-only changes. Group related edits from one request into one release. Follow any explicit instructions for a different scope or version.

## Command line first

Try the command line first for every task. On Windows, prefer background PowerShell. Use Git and GitHub CLI (`gh`) to sync changes, publish releases and check results. If a command fails, diagnose the problem in the terminal. Use the graphical interface only for steps that cannot be completed from the command line. Keep any desktop interaction brief and return to PowerShell for the remaining work.

Set these variables in the current PowerShell process before using Git or GitHub CLI. If a session predates installation, add the per-user CLI directory to that session's PATH.

```powershell
$env:GH_PROMPT_DISABLED = '1'
$env:GIT_TERMINAL_PROMPT = '0'
$env:GCM_INTERACTIVE = 'never'
if (-not (Get-Command gh -ErrorAction SilentlyContinue)) {
    $env:Path = "$env:LOCALAPPDATA\Programs\GitHub CLI\bin;$env:Path"
}
```

Verify the active account with `gh api user --jq .login` and check `git remote get-url origin` before pushing. Never print access tokens or ask for a token in chat.

If GitHub CLI needs device authorization, run the following in a temporary PowerShell process. Give the maintainer the official device link and one-time code so they can approve access personally.

```powershell
$env:GH_BROWSER = 'cmd.exe /d /c echo'
gh auth login --hostname github.com --git-protocol https --web --clipboard=false
```

## Release checklist

1. Review the diff. Include only work intended for this project. Keep personal settings, local paths, credentials and generated binaries out of Git.
2. Use the requested version or increment the patch version by default. Update `VERSION`, the numeric and string versions in `src/app.rc`, and the bilingual release notes in `docs/releases/vX.Y.Z.md`.
3. Export the proposed Git tree to a clean directory with `git archive`. Run `.\build.cmd` and `.\build.cmd test` from the extracted copy to leave the running app untouched. For changes to window behavior, compile `.\build.cmd visibility`. Run tests that need a visible desktop in an isolated test session or with explicit permission. State which tests ran.
4. Push the tested changes with `git push origin main`. The version change triggers the Windows workflow. Use `gh run list --commit <sha>` and `gh run watch <run-id> --exit-status` to check the build, tests and release.
5. Verify the release tag points to the tested commit. Download the public EXE, ZIP and SHA256SUMS.txt, check both hashes, and compare the executable inside the ZIP with the standalone download. Report the release link and any incomplete steps.
6. On this maintainer's Windows PC, install each update at the existing StatBar.exe path and start it automatically. Quit the old instance gracefully, keep its settings and startup path, then confirm the new version is running and receiving samples. Keep a rollback copy only until verification succeeds.
7. After verifying the update, remove obsolete local executables, packages, rollback copies, generated build files and temporary test files. Check the paths and contents first. Preserve user configuration, source files, unrelated files and the running executable. This cleanup applies to the local workspace only.

Keep already published tags and releases intact. This workflow applies to maintainer releases. Contributors can submit pull requests without publishing.
