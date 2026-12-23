<#
.SYNOPSIS
  Ship RUDRA 1.5.0, the final free release. Three runs, from the Windows shell only (AGENTS.md):

    powershell -ExecutionPolicy Bypass -File scripts\RELEASE_1_5_0.ps1          # 1. checks, then PR #109's title and body
    #   every check on GitHub green, then:
    powershell -ExecutionPolicy Bypass -File scripts\RELEASE_1_5_0.ps1 -Merge   # 2. squash-merge PR #109 with our own message
    powershell -ExecutionPolicy Bypass -File scripts\RELEASE_1_5_0.ps1 -Tag     # 3. tag v1.5.0: GitHub builds and publishes it

  Step 2 is a squash merge with this script's message, not GitHub's default: GitHub's default squash message lists
  every commit's message, and one of feature/1.5's commits names an assistant's folder. Main gets one commit,
  credited to FXTD Studios Research only (AGENTS.md).

  Signing (decided 7 Dec 2026): 1.5.0 is released unsigned while SignPath's approval is awaited. With both the secret
  SIGNPATH_API_TOKEN and the variable SIGNPATH_ORGANIZATION_ID set, the tag build sends a signing request and waits up
  to two hours for an approval that cannot come yet (.github/workflows/release.yml), so steps 1 and 3 refuse when both
  are set. -AllowSigning skips that check once SignPath has approved RUDRA.

  -DryRun prints what would change and changes nothing. Safe to run again.
#>
param(
    [switch]$Merge,
    [switch]$Tag,
    [switch]$DryRun,
    [switch]$AllowSigning,
    [int]$Pr = 109,
    [string]$Branch = "feature/1.5",
    [string]$Version = "1.5.0",
    [string]$Previous = "v1.3.3",
    [string]$Repository = "FXTD-Studios/RUDRA",
    [string]$Python = ".venv\Scripts\python.exe",
    [string]$Website = "..\website"
)
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath (Split-Path $PSScriptRoot -Parent)
function Say([string]$m) { Write-Host "`n== $m" -ForegroundColor Cyan }
function Fail([string]$m) { Write-Host "`nFAILED: $m" -ForegroundColor Red; exit 1 }
function Git-Step { & git.exe @args; if ($LASTEXITCODE -ne 0) { Fail "git $args" } }
function Run([string]$what, [scriptblock]$cmd) {
    if ($DryRun) { Write-Host "  (dry run) $what" -ForegroundColor DarkGray; return }
    & $cmd
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) { Fail $what }
}
if (Test-Path .git\index.lock) {   # moved, never deleted (AGENTS.md)
    New-Item -ItemType Directory -Force .git\_stale_locks | Out-Null
    Move-Item .git\index.lock .git\_stale_locks\ -Force
}
$TagName = "v$Version"
$Notes = "docs/RELEASE_NOTES_$Version.md"
$Credit = "Co-authored-by: FXTD Studios Research <research@fxtdstudios.com>"
$Assistant = "(?i)cl" + "aude|anthrop" + "ic"   # in pieces: the check must not find itself
$HasGh = [bool](Get-Command gh -ErrorAction SilentlyContinue)

# Both SignPath settings set = the tag build waits two hours for an approval that cannot come yet.
function Assert-Unsigned {
    if ($AllowSigning) { Write-Host "  -AllowSigning: SignPath settings not checked" -ForegroundColor Yellow; return }
    if (-not $HasGh) {
        Write-Host "  gh is not installed: check by hand that https://github.com/$Repository/settings/secrets/actions does not have" -ForegroundColor Yellow
        Write-Host "  both the secret SIGNPATH_API_TOKEN and the variable SIGNPATH_ORGANIZATION_ID" -ForegroundColor Yellow
        return
    }
    $ErrorActionPreference = "Continue"
    $secrets = (& gh secret list --repo $Repository 2>&1 | Out-String)
    $secretsOk = $LASTEXITCODE -eq 0
    $vars = (& gh variable list --repo $Repository 2>&1 | Out-String)
    $varsOk = $LASTEXITCODE -eq 0
    $ErrorActionPreference = "Stop"
    if (-not ($secretsOk -and $varsOk)) {
        Write-Host "  gh could not list the repository's secrets or variables (an admin's sign-in is needed): check by hand at" -ForegroundColor Yellow
        Write-Host "  https://github.com/$Repository/settings/secrets/actions that SIGNPATH_API_TOKEN and SIGNPATH_ORGANIZATION_ID are not both set" -ForegroundColor Yellow
        return
    }
    $token = $secrets -match "(?m)^SIGNPATH_API_TOKEN\s"
    $org = $vars -match "(?m)^SIGNPATH_ORGANIZATION_ID\s"
    Write-Host ("  SIGNPATH_API_TOKEN secret: {0}; SIGNPATH_ORGANIZATION_ID variable: {1}" -f $(if ($token) { "set" } else { "not set" }), $(if ($org) { "set" } else { "not set" }))
    if ($token -and $org) {
        Fail "both SignPath settings are set: the tag build would wait two hours for a signing approval. Remove one (1.5.0 ships unsigned, decided 7 Dec 2026), or run with -AllowSigning once SignPath has approved RUDRA"
    }
    Write-Host "  The Windows build will be unsigned, with a warning, as decided." -ForegroundColor Green
}

# The release notes as GitHub will post them: no drafts, notes to ourselves or local paths.
function Assert-Notes([string]$text) {
    foreach ($bad in @("TODO", "DRAFT", "<!--", "D:\", "reports/")) {
        if ($text.Contains($bad)) { Fail "$Notes still contains '$bad'" }
    }
    if (-not $text.Contains("# RUDRA 1.5")) { Fail "$Notes does not start with its title" }
}

$MergeSubject = "RUDRA $Version (#$Pr)"
$MergeBody = @"
RUDRA $Version, the final free release: Auto, the Queue, Deliver presets and the SDR as graded, clean skies,
Keep super-whites finished, AI fill v5 steadier and faster at 20 steps, Reflection (Experimental), the Log and
Media panels, the timeline and the playback cache on disk. Notes: $Notes

$Credit
"@

# ==== 3. tag the merge =====================================================================
if ($Tag) {
    Say "Fetch GitHub's main and tags"
    Git-Step fetch origin main --tags --force
    $main = (& git.exe rev-parse origin/main).Trim()
    Write-Host ("origin/main is {0}: {1}" -f $main.Substring(0, 7), (& git.exe log -1 --format=%s origin/main))
    $ErrorActionPreference = "Continue"   # git show of a missing file writes to stderr
    foreach ($check in @(
        @{ file = "pyproject.toml";        text = "version = `"$Version`"" },
        @{ file = "native/CMakeLists.txt"; text = "project(RudraNative VERSION $Version" },
        @{ file = "native/CMakeLists.txt"; text = 'set(RUDRA_RELEASE "" CACHE' },
        @{ file = $Notes;                  text = "# RUDRA 1.5" },
        @{ file = ".gitignore";            text = "Cl" + "aude outputs/" })) {
        $body = (& git.exe show "origin/main:$($check.file)" 2>$null) -join "`n"
        if ($LASTEXITCODE -ne 0) { Fail "$($check.file) is not on origin/main: merge PR #$Pr first (-Merge)" }
        if (-not $body.Contains($check.text)) { Fail "$($check.file) on origin/main lacks $($check.text): merge PR #$Pr first (-Merge)" }
    }
    Assert-Notes ((& git.exe show "origin/main:$Notes") -join "`n")
    $ErrorActionPreference = "Stop"
    $msgs = (& git.exe log "$Previous..origin/main" --format=%B) -join "`n"
    if ($msgs -match $Assistant) { Fail "a commit on main since $Previous names an AI assistant (AGENTS.md): do not tag until it is gone" }
    Write-Host "  version $Version, the notes and the credit on origin/main: OK"
    Say "Signing"
    Assert-Unsigned
    $ErrorActionPreference = "Continue"
    $remoteTag = (& git.exe ls-remote --tags origin "refs/tags/$TagName" 2>$null | Out-String).Trim()
    $ErrorActionPreference = "Stop"
    if ($remoteTag) { Fail "$TagName already exists on GitHub" }
    if (& git.exe tag -l $TagName) { Fail "$TagName already exists here (git tag -d $TagName if it is a mistake)" }
    Say "Tag $TagName at $($main.Substring(0, 7)) and push it"
    Run "git tag" { git tag -a $TagName -m "RUDRA $Version" $main }
    Run "git push tag" { git push origin $TagName }
    if (-not $DryRun) {
        $pushed = ((& git.exe ls-remote origin "refs/tags/$TagName^{}") -split "\s+")[0]
        if ($pushed -ne $main) { Fail "GitHub's $TagName points at $pushed, not $main" }
    }
    Write-Host "  The release run has started (Windows, macOS and Linux, about 25 minutes):" -ForegroundColor Green
    Write-Host "  https://github.com/$Repository/actions/workflows/release.yml" -ForegroundColor Green
    Write-Host "  It publishes $TagName with $Notes as the release text." -ForegroundColor Green
    $Guide = Join-Path $Website "rudra-docs"
    if ((Test-Path (Join-Path $Guide "index.html")) -and (Test-Path $Python) -and (Test-Path "tools\build_user_guide.py")) {
        Say "Rebuild the website's user guide for $Version into $Guide"
        Run "build_user_guide" { & $Python tools/build_user_guide.py --version $Version --tag $TagName --release --out $Guide }
        Write-Host "  Deploy $Guide once the release is published (its download buttons point at $TagName)." -ForegroundColor Green
    } else {
        Write-Host "  No website guide at ${Guide}: run tools/build_user_guide.py --version $Version --tag $TagName --release --out <website>\rudra-docs" -ForegroundColor Yellow
    }
    exit 0
}

# ==== 2. squash-merge PR #109 with our own message =========================================
if ($Merge) {
    if (-not $HasGh) { Fail "gh is not installed: merge PR #$Pr on GitHub with 'Squash and merge', and replace GitHub's message with the subject and body this script prints with -DryRun" }
    if ($MergeBody -match $Assistant) { Fail "the merge message names an AI assistant" }
    Say "PR #$Pr checks"
    $ErrorActionPreference = "Continue"
    & gh pr checks $Pr --repo $Repository
    $green = $LASTEXITCODE -eq 0
    $ErrorActionPreference = "Stop"
    if (-not $green) { Fail "PR #$Pr has checks that are not green (above): fix them first" }
    Say "Squash-merge PR #$Pr as one commit"
    Write-Host "  subject: $MergeSubject"
    $MergeBody -split "`n" | ForEach-Object { Write-Host "  | $_" }
    $bodyFile = "tmp\merge_msg_$Version.txt"   # a file, so Windows PowerShell passes the lines to gh as they are
    New-Item -ItemType Directory -Force tmp | Out-Null
    [IO.File]::WriteAllText((Join-Path (Get-Location) $bodyFile), $MergeBody.Replace("`r`n", "`n"))
    Run "gh pr merge" { gh pr merge $Pr --repo $Repository --squash --subject $MergeSubject --body-file $bodyFile }
    if (-not $DryRun) {
        Git-Step fetch origin main
        $last = (& git.exe log -1 --format=%B origin/main) -join "`n"
        if ($last -match $Assistant) { Fail "origin/main's merge commit names an AI assistant: tell FXTD before tagging" }
        if (-not $last.Contains($Credit)) { Write-Host "  origin/main's last commit lacks the credit line: is it the merge?" -ForegroundColor Yellow }
        Write-Host ("  origin/main is now {0}: {1}" -f (& git.exe rev-parse --short origin/main).Trim(), (& git.exe log -1 --format=%s origin/main)) -ForegroundColor Green
    }
    Say "Next: scripts\RELEASE_1_5_0.ps1 -Tag"
    exit 0
}

# ==== 1. checks, then the PR's title and body ==============================================
Say "Check $Branch is ready"
$cur = (& git.exe rev-parse --abbrev-ref HEAD).Trim()
if ($cur -ne $Branch) { Fail "on branch $cur, not $Branch" }
$dirty = @(& git.exe --no-optional-locks status --short --untracked-files=no)
if ($dirty.Count) { $dirty | Select-Object -First 10 | ForEach-Object { Write-Host "  $_" }; Fail "uncommitted changes (above): commit or put them aside first" }
Git-Step fetch origin main $Branch
$here = (& git.exe rev-parse $Branch).Trim(); $there = (& git.exe rev-parse "origin/$Branch").Trim()
if ($here -ne $there) { Fail "$Branch is not pushed (here $($here.Substring(0, 7)), GitHub $($there.Substring(0, 7)))" }
if (-not (Select-String -Path pyproject.toml -Pattern "^version = `"$([regex]::Escape($Version))`"" -Quiet)) { Fail "pyproject.toml is not version $Version" }
if (-not (Select-String -Path native\CMakeLists.txt -Pattern "project\(RudraNative VERSION $([regex]::Escape($Version))" -Quiet)) { Fail "native/CMakeLists.txt is not VERSION $Version" }
if (-not (Test-Path $Notes)) { Fail "no $Notes" }
Assert-Notes (Get-Content $Notes -Raw)
if (-not (Select-String -Path .gitignore -Pattern ("^Cl" + "aude outputs/") -Quiet)) { Fail ".gitignore does not ignore the assistant's output folder" }
Write-Host "  version $Version, the notes and .gitignore: OK"

Say "No third-party product names in the tracked files"
$Banned = "bee" + "ble|swi" + "tch ?hdr|light" + "ricks|\bl" + "tx"   # in pieces, as $Assistant
$names = & git.exe --no-optional-locks grep -n -I -i -E $Banned -- . ":(exclude)tmp" ":(exclude)dist"
if ($names) { $names | Select-Object -First 10 | ForEach-Object { Write-Host "  $_" }; Fail "remove the names above before release" }
Write-Host "  none"

Say "Commit messages"
$ahead = @(& git.exe log "origin/main..$Branch" --format="%h %s")
Write-Host "  $Branch is $($ahead.Count) commit(s) ahead of origin/main"
$named = @(& git.exe log "origin/main..$Branch" --format="%h" --grep=($Assistant -replace '^\(\?i\)', '') -i -E)
if ($named.Count) {
    Write-Host "  $($named.Count) of them name an AI assistant in their message ($($named -join ', ')): GitHub's default squash message" -ForegroundColor Yellow
    Write-Host "  would carry that to main, so step 2 merges with this script's own message." -ForegroundColor Yellow
}

Say "Signing"
Assert-Unsigned

Say "PR #$Pr"
if ($HasGh) {
    Run "gh pr edit" { gh pr edit $Pr --repo $Repository --title "RUDRA $Version" --body-file $Notes }
    $ErrorActionPreference = "Continue"
    & gh pr checks $Pr --repo $Repository
    $ErrorActionPreference = "Stop"
} else {
    Write-Host "  gh is not installed: set https://github.com/$Repository/pull/$Pr's title to 'RUDRA $Version' and its body to $Notes" -ForegroundColor Yellow
}
Write-Host "`nStep 1 done. When every check is green: scripts\RELEASE_1_5_0.ps1 -Merge, then -Tag." -ForegroundColor Green
