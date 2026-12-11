<#
  RUDRA 1.5 Step 8: render the training pairs through the real SDR paths (mix:v2), cap every scene, and
  write the data report against the gate. CPU and disk only: no GPU is used, so it can run beside other work,
  but it reads and writes hundreds of GB. Safe to stop and re-run: each stage resumes.

      powershell -ExecutionPolicy Bypass -File pipeline\build_pairs_1_5.ps1
      powershell -ExecutionPolicy Bypass -File pipeline\build_pairs_1_5.ps1 -Stages fxtd,report

  Stages (in order; -Stages picks some):
    fxtd     FXTD camera footage -> pairs (pipeline\ingest_fxtd_footage.py --sdr-render mix2), then --finalize
    moves    Poly Haven panoramas -> camera moves (pipeline\render_hdri_moves.py --sdr-render mix2) and their
             video manifest (training\build_video_manifest.py)
    stills   any other HDR source folder -> pairs (pipeline\prepare_pairs.py --sdr-render mix2) and their scene-safe
             manifests (pipeline\build_manifests.py), when -StillsSrc is given (with -Inventory when it has one)
    cap      each pair manifest -> *_capped.jsonl (pipeline\cap_scenes.py --max-share -MaxSceneShare)
    report   pipeline\data_report.py over every manifest made here, against configs\data_gate_1_5.json

  Before it: the vendor LUTs in configs\sdr_luts.json (optional; without them mix:v2 draws the other paths),
  and pipeline\check_sdr_paths.py passing on the paths a corpus claims. A directory never mixes renders made
  with and without the LUTs (each stage's sentinel records the paths it could draw).

  PowerShell 5.1: $ErrorActionPreference stays "Continue" (a Python warning on stderr must not stop a
  multi-hour build); every step checks $LASTEXITCODE.
#>
param(
    [string]  $Repo          = "D:\A.I\Devlopments\rudra",
    [string]  $Python        = "D:\A.I\Devlopments\rudra\.venv\Scripts\python.exe",
    [string]  $OutRoot       = "G:\datasets\corpora\rudra_1_5_mix2",
    [string]  $Panoramas     = "D:\A.I\Devlopments\RUDRA_v02\panoramas",
    [string]  $StillsSrc     = "",
    [string]  $Inventory     = "",
    [string]  $LutConfig     = "",
    [int]     $ClipsPerHdri  = 2,
    [int]     $Frames        = 9,
    [double]  $MaxSceneShare = 0.05,
    [double]  $FxtdHours     = 0,          # stop the FXTD stage after this many hours (0 = run to the end); re-run to resume
    [string[]]$Stages        = @("fxtd", "moves", "stills", "cap", "report")
)

$ErrorActionPreference = "Continue"
$failed = @()
$lut = @()
if ($LutConfig) { $lut = @("--lut-config", $LutConfig) }
New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null
$stamp = Get-Date -Format "yyyy-MM-dd_HHmm"
Push-Location $Repo
try {
    $fxtdOut  = Join-Path $OutRoot "fxtd_camera"
    $movesOut = Join-Path $OutRoot "moves"
    $stillOut = Join-Path $OutRoot "stills"

    if ($Stages -contains "fxtd") {
        Write-Host "== fxtd -> $fxtdOut"
        $budget = @()
        if ($FxtdHours -gt 0) { $budget = @("--time-budget", [string]([int]($FxtdHours * 3600))) }
        & $Python pipeline\ingest_fxtd_footage.py --out $fxtdOut --sdr-render mix2 @lut @budget
        if ($LASTEXITCODE -ne 0) { $failed += "fxtd" }
        else {
            & $Python pipeline\ingest_fxtd_footage.py --out $fxtdOut --finalize
            if ($LASTEXITCODE -ne 0) { $failed += "fxtd finalize" }
        }
    }

    if ($Stages -contains "moves") {
        if (-not (Test-Path $Panoramas)) {
            Write-Host "== moves: skipped, no panoramas at $Panoramas (pipeline\build_moves_corpus.ps1 fetches them)"
        } else {
            Write-Host "== moves -> $movesOut"
            & $Python pipeline\render_hdri_moves.py --hdri-dir $Panoramas --dst $movesOut `
                --clips-per-hdri $ClipsPerHdri --frames $Frames --sdr-render mix2 @lut `
                --done-file (Join-Path $movesOut "rendered.txt")
            if ($LASTEXITCODE -ne 0) { $failed += "moves" }
            else {
                & $Python training\build_video_manifest.py --hdr-dir (Join-Path $movesOut "hdr") `
                    --sdr-dir (Join-Path $movesOut "sdr") --output (Join-Path $movesOut "video_manifest.jsonl") `
                    --clip-length $Frames --frame-step 1
                if ($LASTEXITCODE -ne 0) { $failed += "moves manifest" }
            }
        }
    }

    if ($Stages -contains "stills") {
        if (-not $StillsSrc) {
            Write-Host "== stills: skipped (no -StillsSrc)"
        } else {
            Write-Host "== stills: $StillsSrc -> $stillOut"
            $inv = @()
            if ($Inventory) { $inv = @("--inventory", $Inventory) }
            & $Python pipeline\prepare_pairs.py --src $StillsSrc --dst $stillOut --mode log2_extended --crops 3 `
                --tonemap-ev 0 --sdr-render mix2 @lut @inv
            if ($LASTEXITCODE -ne 0) { $failed += "stills" }
            else {
                # scene-safe train / val / test split and the pair manifest (sdr_hdr_manifest.jsonl)
                & $Python pipeline\build_manifests.py --pairs-dir $stillOut --out-dir $stillOut
                if ($LASTEXITCODE -ne 0) { $failed += "stills manifests" }
            }
        }
    }

    $pairManifests = @()
    foreach ($m in @((Join-Path $fxtdOut "sdr_hdr_manifest.jsonl"), (Join-Path $stillOut "sdr_hdr_manifest.jsonl"))) {
        if (Test-Path $m) { $pairManifests += $m }
    }
    if ($Stages -contains "cap") {
        foreach ($m in $pairManifests) {
            $capped = $m -replace "\.jsonl$", "_capped.jsonl"
            Write-Host "== cap: $m"
            & $Python pipeline\cap_scenes.py $m --out $capped --max-share $MaxSceneShare
            if ($LASTEXITCODE -ne 0) { $failed += "cap ${m}" }
        }
    }

    if ($Stages -contains "report") {
        $forReport = @()
        foreach ($m in $pairManifests) {
            $capped = $m -replace "\.jsonl$", "_capped.jsonl"
            if (Test-Path $capped) { $forReport += $capped } else { $forReport += $m }
        }
        $vm = Join-Path $movesOut "video_manifest.jsonl"
        if (Test-Path $vm) { $forReport += $vm }
        if ($forReport.Count -eq 0) {
            Write-Host "== report: no manifest yet"
        } else {
            New-Item -ItemType Directory -Force -Path (Join-Path $Repo "reports") | Out-Null
            $report = Join-Path $Repo "reports\data_report_1_5_mix2_$stamp.md"
            # The gate judges the training split (PR #109 review): held-out shots must not make up its numbers.
            & $Python pipeline\data_report.py @forReport --gate configs\data_gate_1_5.json --split train `
                --tags-cache reports\content_tags_1_5.jsonl --report $report --json ($report -replace "\.md$", ".json") `
                --sheet ($report -replace "\.md$", "_sheet.png")
            # exit 3 = the gate is not met yet: a result, not a failure of the build; any other non-zero is a crash
            $code = $LASTEXITCODE
            if ($code -ne 0 -and $code -ne 3) { $failed += "report (exit $code)" }
            elseif (-not (Test-Path $report)) { $failed += "report (exit $code, but $report was not written)" }   # PR #109 review
            else {
                if ($code -eq 3) { Write-Host "report: the gate is not met yet" }
                Write-Host "report: $report"
            }
        }
    }
} finally {
    Pop-Location
}
if ($failed.Count -gt 0) { Write-Host ("FAILED: " + ($failed -join ", ")); exit 1 }
Write-Host "done"
