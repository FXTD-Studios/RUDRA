<#
.SYNOPSIS
  Publish RUDRA ACES 2, AI fill v3, AI fill v4 (region re-render, 1.2.4) and AI fill v5 (1.3) to Hugging Face (Apache 2.0), then
  write the models.json the app's Model packages window downloads from.

    powershell -ExecutionPolicy Bypass -File scripts\PUBLISH_HF_MODELS.ps1 -DryRun
    powershell -ExecutionPolicy Bypass -File scripts\PUBLISH_HF_MODELS.ps1
    powershell -ExecutionPolicy Bypass -File scripts\PUBLISH_HF_MODELS.ps1 -Private   # a private repo first

  Uploads dist\hf\rudra-models\ (README model card, LICENSE, NOTICE,
  models\RUDRA_ACES_2\, models\rudra_genfill_v3\, models\rudra_genfill_v4\) to https://huggingface.co/<Repo>.
  1.5 (7 Dec 2026, row 54): v3 and v4 stay on the list for the older RUDRAs that run them (1.2 to 1.3.3); RUDRA 1.5
  leaves them out of its own lists by itself (genfill_model_runs_here), where v5 is the one AI fill.
  Before the upload it checks every file against the expected SHA-256 values.
  Writes dist\hf\models.json, pinned to the uploaded commit; put that file at
  https://www.fxtdstudios.com/rudra-docs/models.json (the app's default index).

  Needs a Hugging Face login with write access to the org, done once:  .venv\Scripts\hf.exe auth login
#>
param([string]$Repo = "fxtdstudios/rudra-models", [string]$Python = ".venv\Scripts\python.exe",
      [ValidateSet("preview", "release")][string]$AcesChannel = "preview",   # release: only a package tools\promote_aces2_release.py staged
      [string]$AcesVersion = "2.0",
      # An app older than the native lock reads a package's "lock" as nothing and would run the model
      # without it (0 EV 0.460, failing the gate): such apps must not download a locked package.
      [string]$AcesMinApp = "1.2.0",
      [switch]$Private, [switch]$DryRun)
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath (Split-Path $PSScriptRoot -Parent)
function Fail([string]$m) { Write-Host "`nFAILED: $m" -ForegroundColor Red; exit 1 }
function Say([string]$m) { Write-Host "`n== $m" -ForegroundColor Cyan }
$Stage = "dist\hf\rudra-models"
if (-not (Test-Path "$Stage\README.md")) { Fail "no $Stage (the staged upload folder)" }
if (-not (Test-Path $Python)) { Fail "no Python at $Python" }

Say "Check the staged files"
$expect = @{
  "models\rudra_genfill_v3\rudra_genfill.safetensors" = "9fff7eb8492ae62619a126d302d9c940403b2e4aa03e02daf79d98142008238a"
  "models\rudra_genfill_v3\brightness.json"           = "34892fb840de138fb3ddd2e2c8e6e3b13c232973ed59ea23338444fcaff2a95a"
  # AI fill v4 (15 Nov 2026): the same values native/app/model_downloads.cpp builds into 1.2.4
  "models\rudra_genfill_v4\rudra_genfill.safetensors" = "406b1dc7b7d3ada5406b396a6aa8c7e5ec9eac8d0be0d04e8038d68b5bf1b390"
  "models\rudra_genfill_v4\registration_v4.json"      = "8f2324358a10feb7599446443af7622a096f360f99d16a12830f5ebc6a68e90d"
  "models\rudra_genfill_v4\report_v4.json"            = "d2f507bbcfdcc0203bec82050a3f5ef89188b12e8310b8b5f5a12d7816b5db8c"
  # AI fill v5 (1.3, 23 Nov 2026): the same values native/app/model_downloads.cpp builds into 1.3.0
  # (tools\finalize_genfill_v5.py writes the two JSON values into both)
  "models\rudra_genfill_v5\rudra_genfill.safetensors" = "5c5d4ab4107088f86bdc8213ae2ec21c1a882cc6d942141f0e12fb7733fda5e6"
  "models\rudra_genfill_v5\registration_v5.json"      = "1d9d6a5a1803ca8704dff357c1a1a06065486ff0d65c272bed979f5a14df1039"
  "models\rudra_genfill_v5\report_v5.json"            = "bc17f9678828e0957efbd4d581c9a1a2cfa783101fa01402873c584173ae2237"
}
if ($expect.Values -match '^@') { Fail "the v5 package's SHA-256 values are not filled in: run tools\finalize_genfill_v5.py" }
# Nothing else may sit in the v4 folder: the app offers a package only when every file is one it knows.
$v4extra = Get-ChildItem "$Stage\models\rudra_genfill_v4" -Recurse -File -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -notin @("rudra_genfill.safetensors", "registration_v4.json", "report_v4.json") }
if ($v4extra) { Fail "unexpected files in models\rudra_genfill_v4 (the app would refuse the package): $($v4extra.Name -join ', ')" }
$v5extra = Get-ChildItem "$Stage\models\rudra_genfill_v5" -Recurse -File -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -notin @("rudra_genfill.safetensors", "registration_v5.json", "report_v5.json") }
if ($v5extra) { Fail "unexpected files in models\rudra_genfill_v5 (the app would refuse the package): $($v5extra.Name -join ', ')" }
# RUDRA ACES 2: its files against its own manifest (7 Nov 2026: the package is no longer one fixed checkpoint).
$acesManifest = Get-Content "$Stage\models\RUDRA_ACES_2\manifest.json" -Raw | ConvertFrom-Json
$expect["models\RUDRA_ACES_2\$($acesManifest.g1_file)"] = $acesManifest.g1_sha256
if ($acesManifest.onnx_file) { $expect["models\RUDRA_ACES_2\$($acesManifest.onnx_file)"] = $acesManifest.onnx_sha256 }
if ($AcesChannel -eq "release") {
    if ($acesManifest.release_authorized -ne $true -or -not $acesManifest.release) {
        Fail "RUDRA ACES 2 is not release-authorized: stage it with tools\promote_aces2_release.py first"
    }
    if (-not $acesManifest.lock) { Fail "the staged RUDRA ACES 2 has no lock; the holdout passed the model with its lock" }
}
Write-Host "RUDRA ACES 2 $AcesVersion, channel $AcesChannel, lock $(if ($acesManifest.lock) { $acesManifest.lock.name } else { 'none' })"
foreach ($k in $expect.Keys) {
    $h = (Get-FileHash (Join-Path $Stage $k) -Algorithm SHA256).Hash.ToLower()
    if ($h -ne $expect[$k]) { Fail "$k has SHA-256 $h, expected $($expect[$k])" }
    Write-Host "  ok  $k"
}
$weights = Get-ChildItem $Stage -Recurse -File | Where-Object { $_.FullName -match 'sdr2hdr_|shadow_v1|\.ckpt$' }
if ($weights) { Fail "non-commercial Beta 2 weights are in the stage: $($weights.Name -join ', ')" }
# CI's shipped-model check (scripts\ci_shipped_model.sh) refuses any other files: it must name
# these before they go up (9 Nov 2026: the 8 Nov publish left it on the previous package).
$ciScript = Get-Content "scripts\ci_shipped_model.sh" -Raw
foreach ($pair in @(@("G1_TS", $acesManifest.g1_sha256), @("G1_ONNX", $acesManifest.onnx_sha256))) {
    if ($pair[1] -and $ciScript -notmatch "(?m)^$($pair[0])=$($pair[1])\s*$") {
        Fail "scripts\ci_shipped_model.sh does not say $($pair[0])=$($pair[1]): update it (and commit) before publishing"
    }
}

Say "Hugging Face tools"
# No --upgrade and an upper bound: the same venv runs the AI fill, whose diffusers and
# transformers need huggingface_hub < 2 (8 Nov 2026: 2.4.0 broke their import).
& $Python -m pip install --quiet "huggingface_hub>=0.34,<2"
if ($LASTEXITCODE -ne 0) { Fail "pip install huggingface_hub" }
$who = & $Python -c "from huggingface_hub import whoami; print(whoami()['name'])" 2>$null
if ($LASTEXITCODE -ne 0 -or -not $who) { Fail "not logged in to Hugging Face: run  $(Split-Path $Python)\hf.exe auth login  (a write token for the org)" }
Write-Host "logged in as $who"

if ($DryRun) {
    Get-ChildItem $Stage -Recurse -File | ForEach-Object { "{0,12:N0}  {1}" -f $_.Length, $_.FullName.Substring((Resolve-Path $Stage).Path.Length + 1) }
    Write-Host "`nDry run: would upload the files above to https://huggingface.co/$Repo$(if ($Private) {' (private)'})." -ForegroundColor Yellow
    exit 0
}

Say "Upload to $Repo"
$py = @"
import sys
from huggingface_hub import HfApi
repo, stage, private = sys.argv[1], sys.argv[2], sys.argv[3] == '1'
api = HfApi()
api.create_repo(repo, repo_type='model', private=private, exist_ok=True)
info = api.upload_folder(repo_id=repo, repo_type='model', folder_path=stage,
                         commit_message='RUDRA ACES 2, AI fill v3, v4 and v5 (Apache 2.0)')
print(info.oid)
"@
$sha = & $Python -c $py $Repo $Stage $(if ($Private) { "1" } else { "0" })
if ($LASTEXITCODE -ne 0 -or -not $sha) { Fail "upload (check write access to $Repo)" }
$sha = ($sha | Select-Object -Last 1).Trim()
Write-Host "uploaded: https://huggingface.co/$Repo/tree/$sha" -ForegroundColor Green

Say "models.json for the app"
& $Python tools\make_models_json.py --repo $Repo --revision $sha --prefix models --out dist\hf\models.json `
    --model "$Stage\models\RUDRA_ACES_2" --id RUDRA_ACES_2 --title "RUDRA ACES 2" --version $AcesVersion --channel $AcesChannel --kind aces_v2 `
        --min-app $(if ($acesManifest.lock) { $AcesMinApp } else { "1.0.0" }) `
        --summary "Learned ACES 2.0: rebuilds clipped highlights through the ACES 2.0 view; the SDR codes are kept" `
        --licence "Apache-2.0" --licence-url "https://huggingface.co/$Repo/blob/main/LICENSE" `
    --model "$Stage\models\rudra_genfill_v3" --id rudra_genfill_v3 --title "RUDRA AI fill v3 (experimental)" --version 3.0 --channel preview --kind genfill `
        --summary "LoRA for Wan2.1-VACE-1.3B + brightness estimator: fills fully clipped highlights; needs the base model, Python and a 16 GB GPU" `
        --licence "Apache-2.0" --licence-url "https://huggingface.co/$Repo/blob/main/LICENSE" `
    --model "$Stage\models\rudra_genfill_v4" --id rudra_genfill_v4 --title "RUDRA AI fill v4, region re-render (experimental)" --version 4.3 --channel preview --kind genfill --min-app 1.2.4 `
        --summary "LoRA for Wan2.1-VACE-1.3B: draws a whole bright region again (a window, a door, a sky); tested on the analytic route; needs the base model, Python and a 16 GB GPU" `
        --licence "Apache-2.0" --licence-url "https://huggingface.co/$Repo/blob/main/LICENSE" `
    --model "$Stage\models\rudra_genfill_v5" --id rudra_genfill_v5 --title "RUDRA AI fill v5" --version 5.0 --channel preview --kind genfill --min-app 1.3.0 `
        --summary "LoRA for Wan2.1-VACE-1.3B: redraws a bright region (lamps, thin edges, doors, glare); RUDRA 1.3 and later run it, and from 1.5 it is the one AI fill; needs the base model, Python and a 16 GB GPU" `
        --licence "Apache-2.0" --licence-url "https://huggingface.co/$Repo/blob/main/LICENSE"
if ($LASTEXITCODE -ne 0) { Fail "make_models_json.py" }
Write-Host "`nDone. Publish dist\hf\models.json at https://www.fxtdstudios.com/rudra-docs/models.json" -ForegroundColor Green
if ($Private) { Write-Host "The repo is PRIVATE: the app cannot download from it until you make it public on huggingface.co." -ForegroundColor Yellow }
