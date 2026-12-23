<#
.SYNOPSIS
  The RUDRA beta for Windows x64: a self-contained folder and its ZIP.

.DESCRIPTION
  Builds RUDRA.exe and rudra-native.exe (Release; ONNX Runtime with DirectML,
  OpenCV still decode, the QRhi viewer on Qt 6.8), then makes
    dist\beta\RUDRA-<version>-windows-x64\
      RUDRA.exe, rudra-native.exe, Qt (windeployqt), the MSVC runtime,
      onnxruntime.dll, DirectML.dll, opencv_world*.dll,
      models\   the package(s) from dist\models
      ffmpeg\   ffmpeg.exe, ffprobe.exe and their LICENSE (gyan.dev "full" build, GPL)
      LICENSE, NOTICE, LICENSE-weights, "Read me first.md"
  dist\beta\RUDRA-<version>-windows-x64.zip, and the installer
  dist\beta\RUDRA-<version>-windows-x64-setup.exe (Inno Setup 6, installed for
  this user from jrsoftware.org when missing; -NoInstaller skips it), each with
  its SHA-256. The MSVC runtime is copied from Visual Studio's VC\Redist folder.

  Needs what NATIVE_PHASE3_EXIT.ps1 needs: Visual Studio 2022 or 2026 (or the
  Build Tools) with the C++ tools, a Python for aqtinstall, and a model package
  (NATIVE_GATE_A.ps1 -Checkpoint checkpoints\sdr2hdr_image_v8.pt exports dist\models\sdr2hdr_image_v8).

  Movies need an ffmpeg with libx265, prores_ks and zscale. The package
  carries one (since beta 6): the gyan.dev "full" build of the version below,
  downloaded once into tmp\native_deps and checked against its pinned SHA-256,
  in <package>\ffmpeg\, which the app and the CLI put first on their PATH
  (platform/tools.hpp; RUDRA_FFMPEG_DIR=path makes them use the PATH's own).
  That build is GPL v3: its LICENSE and README (with where its source is) go
  beside it, and NOTICE says so. -NoFfmpeg leaves it out.

  Signing (optional): with RUDRA_SIGN_PFX (a .pfx code-signing certificate)
  and RUDRA_SIGN_PASSWORD set, RUDRA.exe, rudra-native.exe and the installer
  are signed with signtool and timestamped; without them nothing is signed and
  Windows SmartScreen warns on first start.

.EXAMPLE
  .\scripts\PACKAGE_WINDOWS.ps1
  .\scripts\PACKAGE_WINDOWS.ps1 -Tests        # also build and run the app's Qt tests
  .\scripts\PACKAGE_WINDOWS.ps1 -SkipBuild    # package the last build
  .\scripts\PACKAGE_WINDOWS.ps1 -NoInstaller  # the ZIP alone, without Inno Setup
  .\scripts\PACKAGE_WINDOWS.ps1 -NoModels -NoInstaller # isolated analytic evaluation ZIP; no clearance implied
  .\scripts\PACKAGE_WINDOWS.ps1 -NoModels -WithAcesEngine   # 1.0: analytic, plus the learned ACES 2.0 engine;
                                                            # its model is downloaded in the app (Model packages)
  .\scripts\PACKAGE_WINDOWS.ps1 -PublicRelease -Tests      # 1.0.3+: what release.yml builds. No model weights
                                                            # at all (every model is a download with its licence),
                                                            # the normal RUDRA installer, dist\beta; refused if
                                                            # tools\check_package_weights.py finds any weight.

  Beta 2 weights (sdr2hdr_*, non-commercial) are refused in every package unless
  -AllowNonCommercialWeights is given, which is for internal builds only.

  -WithAcesEngine (29 Oct 2026): rudra-native.exe from -AcesBuild (built by
  NATIVE_ACES_V2.ps1: OCIO 2.5.2, the same commands plus aces-v2 and aces-v2-serve)
  replaces the analytic-only one, with every DLL beside it; LibTorch's DLLs come
  from -TorchPython's torch\lib unless -NoLibTorch (DirectML and CPU only, a much
  smaller package). The package is refused when that engine cannot start on its
  own (PATH reduced to Windows' folders).
  # -BuildDirectory build\native_phase3 -SkipBuild reuses an explicitly selected build.
#>
[CmdletBinding()]
param(
    [string]$Python = "python",
    [string]$QtVersion = "6.8.3",
    # 1.24.4 (11 Nov 2026): the last ONNX Runtime published with DirectML; 1.22.0 read a crafted
    # model's external data from outside its folder (fixed in 1.24.1).
    [string]$OrtVersion = "1.24.4",
    # 4.14.0 (11 Nov 2026): 4.10.0 and 4.11.0 have CVE-2025-53644, a heap write on a crafted JPEG.
    # The SHA-256 is the release asset's digest as GitHub publishes it; another version needs its own.
    [string]$OpenCvVersion = "4.14.0",
    [string]$OpenCvSha256 = "5f266a8b73bed535962d7e861a6457e32a0dd5f463ad0a7cf8707a135469be63",
    [string]$InnoSetup = "",
    [switch]$SkipBuild,
    [switch]$Tests,
    [switch]$NoInstaller,
    [switch]$NoModels,
    [string]$BuildDirectory = "",
    # Rehearse a release without replacing a prior installer, ZIP or staged tree.
    [switch]$Isolated,
    [switch]$InstallBuildTools,
    [switch]$NoFfmpeg,
    # Internal opt-in directory holding the verified rudra-12.exe and pristine FFmpeg archive.
    [string]$ExperimentalCodec12 = "",
    [string]$FfmpegVersion = "8.1.2",
    # The pinned build's SHA-256 (GyanD/codexffmpeg release asset, its digest on GitHub, 11 Nov 2026).
    # 8.1.2 replaces 7.1.1, which has CVE-2025-9951 (JPEG 2000 decoder); gyan.dev has no later 7.1 build.
    # Another -FfmpegVersion needs its own: -FfmpegSha256 <hash>.
    [string]$FfmpegSha256 = "b8cdefab5f50590a076c27c2b56b0294a0e6154faded28ba1ba05ebc4f801f57",
    [switch]$WithAcesEngine,
    [string]$AcesBuild = "build\native_aces_v2",
    [string]$TorchPython = ".venv\Scripts\python.exe",
    [switch]$NoLibTorch,
    # 1 Nov 2026: the learned ACES 2.0 engine is in every package (rudra-native aces-v2 /
    # aces-v2-serve on ONNX Runtime, DirectML or CPU), with OpenColorIO 2.5.2 built here once.
    [string]$OcioVersion = "2.5.2",
    [string]$OcioSha256 = "722601e01b78b7a12da4829cb450674935f404b0e508f3f20046fa77570e3272",
    [switch]$NoOcio,
    # 1 Nov 2026 (1.0.3): the public package. 1.0.0 to 1.0.2 bundled sdr2hdr_image_v8
    # (non-commercial) from dist\models; a public package now carries no weights.
    [switch]$PublicRelease,
    [switch]$AllowNonCommercialWeights,
    # 1.2.5: stop after the package folder is built and checked, before the ZIP and the installer.
    # release.yml signs the folder's executables (SignPath), then PACKAGE_WINDOWS_ARCHIVE.ps1 makes both.
    [switch]$NoArchive,
    # 20 Dec 2026: the After Effects and Premiere Pro plug-in (native/adobe), built when Adobe's After Effects SDK is
    # unpacked here or in tmp\native_deps\AfterEffectsSDK (its licence keeps it out of the repo, so CI builds none);
    # Help > Install the After Effects and Premiere Pro plug-in copies it. -NoAdobe leaves it out.
    [string]$AdobeSdk = "",
    [switch]$NoAdobe
)

$ErrorActionPreference = "Stop"
if ($ExperimentalCodec12) {
    if ($PublicRelease -or $NoFfmpeg) { throw "Experimental 12-bit packaging requires an internal build with FFmpeg." }
    $ExperimentalCodec12 = (Resolve-Path -LiteralPath $ExperimentalCodec12).Path
}
$Repo = Split-Path -Parent $PSScriptRoot
Set-Location $Repo
$Deps = Join-Path $Repo "tmp\native_deps"
$QtRoot = Join-Path $Deps "Qt\$QtVersion\msvc2022_64"
$Build = Join-Path $Repo "build\native_release"
if ($BuildDirectory) { $Build = (Resolve-Path -LiteralPath $BuildDirectory).Path }
New-Item -ItemType Directory -Force -Path $Deps | Out-Null

# 20 Dec 2026: Adobe's SDK, given or found (the folder holding Examples\Headers\AE_Effect.h).
$AdobeSdkDir = $null
if (-not $NoAdobe) {
    $cands = @()
    if ($AdobeSdk) { $cands += $AdobeSdk }
    $cands += (Join-Path $Deps "AfterEffectsSDK\AfterEffectsSDK"), (Join-Path $Deps "AfterEffectsSDK")
    foreach ($c in $cands) {
        if ($c -and (Test-Path (Join-Path $c "Examples\Headers\AE_Effect.h"))) { $AdobeSdkDir = (Resolve-Path $c).Path; break }
    }
    if ($AdobeSdk -and -not $AdobeSdkDir) { Write-Host "FAILED: -AdobeSdk $AdobeSdk holds no Examples\Headers\AE_Effect.h" -ForegroundColor Red; exit 1 }
}

function Say($m) { Write-Host "`n== $m" -ForegroundColor Cyan }
function Fail($m) { Write-Host "FAILED: $m" -ForegroundColor Red; exit 1 }
. (Join-Path $PSScriptRoot "native_toolchain.ps1")

$Models = Join-Path $Repo "dist\models"
if ($PublicRelease -and $NoModels) { Fail "-PublicRelease already bundles no models; drop -NoModels" }
$BundleModels = -not $NoModels -and -not $PublicRelease
if ($BundleModels -and -not (Get-ChildItem $Models -Recurse -Filter manifest.json -ErrorAction SilentlyContinue)) {
    Fail "no model package in dist\models (run NATIVE_GATE_A.ps1 first)"
}
if ($BundleModels -and -not $AllowNonCommercialWeights) {
    $nc = Get-ChildItem $Models -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^sdr2hdr_|shadow_v1|shadow_s[23]|temporal_v1' }
    if ($nc) { Fail ("dist\models holds non-commercial Beta 2 weights ({0}); the package is AGPL-3.0. -AllowNonCommercialWeights for an internal build only" -f (($nc | Select-Object -First 3 | ForEach-Object Name) -join ', ')) }
}

# ---------------------------------------------------------------------------
Say "Dependencies"
if (-not (Test-Path (Join-Path $QtRoot "bin\qsb.exe"))) {
    & $Python -m pip install --quiet --upgrade aqtinstall
    if ($LASTEXITCODE -ne 0) { Fail "pip install aqtinstall" }
    & $Python -m aqt install-qt windows desktop $QtVersion win64_msvc2022_64 -m qtshadertools -O (Join-Path $Deps "Qt")
    if ($LASTEXITCODE -ne 0) { Fail "aqt install-qt" }
}
Write-Host "Qt at $QtRoot"

function Get-Nupkg($id, $version, $dest) {
    if (-not (Test-Path $dest)) {
        $zip = Join-Path $Deps "$id.$version.zip"
        $url = "https://api.nuget.org/v3-flatcontainer/$($id.ToLower())/$version/$($id.ToLower()).$version.nupkg"
        Write-Host "download $url"
        Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
        Expand-Archive -Path $zip -DestinationPath $dest -Force
        Remove-Item $zip
    }
    return $dest
}
$OrtPkg = Get-Nupkg "Microsoft.ML.OnnxRuntime.DirectML" $OrtVersion (Join-Path $Deps "ort-dml-$OrtVersion")
$nuspec = Get-ChildItem $OrtPkg -Filter *.nuspec | Select-Object -First 1
[xml]$spec = Get-Content $nuspec.FullName
$dmlDep = $spec.SelectNodes("//*[local-name()='dependency' and @id='Microsoft.AI.DirectML']") | Select-Object -First 1
$DmlVersion = if ($dmlDep) { $dmlDep.version.Trim("[]() ").Split(",")[0] } else { "1.15.4" }
$DmlPkg = Get-Nupkg "Microsoft.AI.DirectML" $DmlVersion (Join-Path $Deps "directml-$DmlVersion")
$OrtRoot = Join-Path $Deps "ort-root-$OrtVersion"
New-Item -ItemType Directory -Force -Path "$OrtRoot\include", "$OrtRoot\lib" | Out-Null
Copy-Item "$OrtPkg\build\native\include\*" "$OrtRoot\include\" -Force
Copy-Item "$OrtPkg\runtimes\win-x64\native\*" "$OrtRoot\lib\" -Force
$DmlDll = Get-ChildItem "$DmlPkg\bin\x64-win" -Filter DirectML.dll | Select-Object -First 1
if (-not $DmlDll) { Fail "DirectML.dll not found in $DmlPkg" }
# The two NuGet packages are not pinned by hash (11 Nov 2026 security review), so the DLLs that go
# into the package are checked by their signature instead: valid, and Microsoft's.
foreach ($dll in @((Join-Path $OrtRoot "lib\onnxruntime.dll"), $DmlDll.FullName)) {
    $sig = Get-AuthenticodeSignature -FilePath $dll
    if ($sig.Status -ne "Valid" -or $sig.SignerCertificate.Subject -notmatch "O=Microsoft Corporation") {
        Fail "$dll is not signed by Microsoft (signature: $($sig.Status), $($sig.SignerCertificate.Subject)): not packaged"
    }
}
Write-Host "ONNX Runtime $OrtVersion (DirectML), DirectML $DmlVersion"

$CvRoot = Join-Path $Deps "opencv-$OpenCvVersion"
$CvBuild = Join-Path $CvRoot "opencv\build"
if (-not (Test-Path (Join-Path $CvBuild "OpenCVConfig.cmake"))) {
    $exe = Join-Path $Deps "opencv-$OpenCvVersion-windows.exe"
    $url = "https://github.com/opencv/opencv/releases/download/$OpenCvVersion/opencv-$OpenCvVersion-windows.exe"
    Write-Host "download $url"
    Invoke-WebRequest -Uri $url -OutFile $exe -UseBasicParsing
    $cvGot = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
    if ($cvGot -ne $OpenCvSha256.ToLower()) {
        Remove-Item $exe
        Fail "OpenCV $OpenCvVersion SHA-256 is $cvGot, expected $OpenCvSha256 (a different file: not run)"
    }
    $p = Start-Process -FilePath $exe -ArgumentList @("-o`"$CvRoot`"", "-y") -Wait -PassThru
    if ($p.ExitCode -ne 0 -or -not (Test-Path (Join-Path $CvBuild "OpenCVConfig.cmake"))) { Fail "OpenCV extract" }
    Remove-Item $exe
}
$CvLib = Get-ChildItem (Join-Path $CvBuild "x64") -Directory | Where-Object { $_.Name -match "^vc\d+$" } |
         Sort-Object { [int]($_.Name.Substring(2)) } -Descending | Select-Object -First 1
if (-not $CvLib) { Fail "no vcNN folder under $CvBuild\x64" }
$CvConfigDir = Join-Path $CvLib.FullName "lib"
$CvDll = Get-ChildItem (Join-Path $CvBuild "x64") -Recurse -Filter "opencv_world*.dll" |
         Where-Object { $_.Name -notmatch "d\.dll$" } | Select-Object -First 1
if (-not $CvDll) { Fail "opencv_world DLL not found under $CvBuild" }

# ffmpeg (product item 2): the gyan.dev "full" build, pinned by hash.
$FfDir = $null
if (-not $NoFfmpeg) {
    $FfRoot = Join-Path $Deps "ffmpeg-$FfmpegVersion-full_build"
    if (-not (Test-Path (Join-Path $FfRoot "bin\ffmpeg.exe"))) {
        $zip = Join-Path $Deps "ffmpeg-$FfmpegVersion-full_build.zip"
        $url = "https://github.com/GyanD/codexffmpeg/releases/download/$FfmpegVersion/ffmpeg-$FfmpegVersion-full_build.zip"
        Write-Host "download $url"
        Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
        $got = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
        if ($got -ne $FfmpegSha256.ToLower()) {
            Remove-Item $zip -Force
            Fail "ffmpeg $FfmpegVersion SHA-256 is $got, expected $FfmpegSha256 (a different file: not packaged)"
        }
        Expand-Archive -Path $zip -DestinationPath $Deps -Force
        Remove-Item $zip
    }
    foreach ($f in @("bin\ffmpeg.exe", "bin\ffprobe.exe", "LICENSE")) {
        if (-not (Test-Path (Join-Path $FfRoot $f))) { Fail "ffmpeg build incomplete: $f missing in $FfRoot" }
    }
    $FfDir = $FfRoot
    Write-Host "ffmpeg $FfmpegVersion (gyan.dev full build) at $FfRoot"
}

# OpenColorIO 2.5.2 (1 Nov 2026), for the learned ACES 2.0 engine: the model is pinned to its
# built-in ACES configs, and no package manager ships exactly that version. One DLL with its
# own dependencies inside (OCIO_INSTALL_EXT_PACKAGES=ALL), built once into tmp\native_deps.
$OcioRoot = Join-Path $Deps "ocio-$OcioVersion"
function Build-Ocio([string]$cmake, [string]$generator) {
    if (Test-Path (Join-Path $OcioRoot "lib\cmake\OpenColorIO\OpenColorIOConfig.cmake")) { return $OcioRoot }
    Say "OpenColorIO $OcioVersion (once)"
    $src = Join-Path $Deps "OpenColorIO-$OcioVersion"
    if (-not (Test-Path (Join-Path $src "CMakeLists.txt"))) {
        $tgz = Join-Path $Deps "ocio-$OcioVersion.tar.gz"
        $url = "https://github.com/AcademySoftwareFoundation/OpenColorIO/archive/refs/tags/v$OcioVersion.tar.gz"
        Write-Host "download $url"
        Invoke-WebRequest -Uri $url -OutFile $tgz -UseBasicParsing
        # The source of 2.5.2 as GitHub archives the tag (SHA-256 taken 11 Nov 2026). Another -OcioVersion,
        # or an archive GitHub has regenerated, needs its own: -OcioSha256 <hash>.
        $ocioGot = (Get-FileHash $tgz -Algorithm SHA256).Hash.ToLower()
        if ($ocioGot -ne $OcioSha256.ToLower()) {
            Remove-Item $tgz
            Fail "OpenColorIO $OcioVersion SHA-256 is $ocioGot, expected $OcioSha256 (a different file: not built)"
        }
        # Windows' own tar (bsdtar): Git's GNU tar, first on a CI runner's PATH, reads "D:\..." as a
        # host name ("Cannot connect to D:", the 1.1.0 release build, 6 Nov 2026).
        $tarExe = Join-Path $env:SystemRoot "System32\tar.exe"
        if (-not (Test-Path $tarExe)) { $tarExe = "tar" }
        & $tarExe -xzf $tgz -C $Deps | Out-Host   # into the console, not the return value
        if ($LASTEXITCODE -ne 0) { Fail "OpenColorIO source" }
        Remove-Item $tgz
    }
    $ob = Join-Path $Deps "ocio-$OcioVersion-build"
    & $cmake -S $src -B $ob -G $generator -A x64 -Wno-dev "-DCMAKE_INSTALL_PREFIX=$OcioRoot" -DBUILD_SHARED_LIBS=ON `
        -DOCIO_INSTALL_EXT_PACKAGES=ALL -DOCIO_BUILD_APPS=OFF -DOCIO_BUILD_PYTHON=OFF -DOCIO_BUILD_TESTS=OFF `
        -DOCIO_BUILD_GPU_TESTS=OFF -DOCIO_BUILD_DOCS=OFF -DOCIO_BUILD_OPENFX=OFF | Out-Host   # into the console, not the return value
    if ($LASTEXITCODE -ne 0) { Fail "OpenColorIO configure" }
    # Not --parallel: the ext packages are git clones whose submodule updates start Git's sh.exe,
    # and several at once fail its first init ("add_item ... failed", 8 Nov 2026). Built once.
    & $cmake --build $ob --config Release | Out-Host   # into the console, not the return value
    if ($LASTEXITCODE -ne 0) { Fail "OpenColorIO build" }
    & $cmake --install $ob --config Release | Out-Host   # into the console, not the return value
    if ($LASTEXITCODE -ne 0) { Fail "OpenColorIO install" }
    return $OcioRoot
}
function Get-OcioDll {
    $d = Get-ChildItem (Join-Path $OcioRoot "bin") -Filter "OpenColorIO*.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $d) { Fail "no OpenColorIO DLL in $OcioRoot\bin" }
    return $d.FullName
}

# Signing: signtool from the Windows SDK, with RUDRA_SIGN_PFX / RUDRA_SIGN_PASSWORD.
function Find-SignTool {
    $c = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (Test-Path $kits) {
        $t = Get-ChildItem $kits -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
             Where-Object { $_.FullName -match "\\x64\\" } | Sort-Object FullName -Descending | Select-Object -First 1
        if ($t) { return $t.FullName }
    }
    return $null
}
$Sign = $null
if ($env:RUDRA_SIGN_PFX) {
    if (-not (Test-Path $env:RUDRA_SIGN_PFX)) { Fail "RUDRA_SIGN_PFX names no file: $env:RUDRA_SIGN_PFX" }
    $Sign = Find-SignTool
    if (-not $Sign) { Fail "RUDRA_SIGN_PFX is set but signtool.exe was not found (Windows SDK)" }
    Write-Host "signing with $Sign"
}
function Invoke-Sign([string[]]$files) {
    if (-not $Sign) { return }
    $a = @("sign", "/fd", "SHA256", "/f", $env:RUDRA_SIGN_PFX, "/tr", "http://timestamp.digicert.com", "/td", "SHA256")
    if ($env:RUDRA_SIGN_PASSWORD) { $a += @("/p", $env:RUDRA_SIGN_PASSWORD) }
    & $Sign @a @files
    if ($LASTEXITCODE -ne 0) { Fail "signtool sign" }
    & $Sign verify /pa @files | Out-Null
    if ($LASTEXITCODE -ne 0) { Fail "signtool verify" }
}

# ---------------------------------------------------------------------------
if (-not $SkipBuild) {
    Say "Configure and build (Visual Studio, Release)"
    $tc = Find-NativeToolchain
    if (-not $tc -and $InstallBuildTools) {
        if (-not (Install-NativeBuildTools)) { Fail "Build Tools install" }
        $tc = Find-NativeToolchain
    }
    if (-not $tc) { Fail "no C++ toolchain (see above)" }
    $cmake = $tc.CMake
    $OcioFlags = @()
    if (-not $NoOcio) {
        $OcioRoot = Build-Ocio $cmake $tc.Generator
        $OcioFlags = @("-DRUDRA_WITH_OCIO=ON", "-DOpenColorIO_DIR=$OcioRoot\lib\cmake\OpenColorIO")
    }
    Reset-StaleCMakeCache $Build $tc.Generator
    # Keep the single no-SDK argument in an array when splatting into CMake.
    $AdobeFlags = @("-DRUDRA_BUILD_ADOBE=OFF")
    if ($AdobeSdkDir) {
        $AdobeFlags = @("-DRUDRA_BUILD_ADOBE=ON", "-DRUDRA_AE_SDK_DIR=$AdobeSdkDir")
    }
    Write-Host ("After Effects and Premiere Pro plug-in: " + $(if ($AdobeSdkDir) { "built with the SDK in $AdobeSdkDir" } else { "not built (no Adobe SDK)" }))
    $testsFlag = if ($Tests) { "ON" } else { "OFF" }
    & $cmake -S native -B $Build -G $tc.Generator -A x64 `
        "-DRUDRA_BUILD_TESTS=$testsFlag" -DRUDRA_BUILD_CLI=ON -DRUDRA_BUILD_APP=ON -DRUDRA_BUILD_RENDER=ON `
        -DRUDRA_WITH_ONNXRUNTIME=ON "-DONNXRUNTIME_ROOT=$OrtRoot" -DRUDRA_WITH_LIBTORCH=OFF `
        -DRUDRA_WITH_OPENCV=ON "-DOpenCV_DIR=$CvConfigDir" "-DCMAKE_PREFIX_PATH=$QtRoot" @OcioFlags -DRUDRA_BUILD_OFX=ON -DRUDRA_OPENEXR_FETCH=ON `
        @AdobeFlags
    if ($LASTEXITCODE -ne 0) { Fail "cmake configure" }
    $targets = @("RUDRA", "rudra-native", "rudra_ofx_plugin")   # 26 Nov 2026: the OFX plug-in, installed from Help
    if ($AdobeSdkDir) { $targets += "rudra_adobe_plugin" }        # 20 Dec 2026: RUDRA.aex, installed from Help
    if ($Tests) { $targets += "rudra_app_tests" }
    & $cmake --build $Build --config Release --parallel --target $targets
    if ($LASTEXITCODE -ne 0) { Fail "build" }
}
$App = Join-Path $Build "app\Release\RUDRA.exe"
$Cli = Join-Path $Build "cli\Release\rudra-native.exe"
foreach ($e in @($App, $Cli)) { if (-not (Test-Path $e)) { Fail "not built: $e" } }

if ($Tests) {
    Say "The app's Qt tests (offscreen)"
    $AppTests = Join-Path $Build "app\Release\rudra_app_tests.exe"
    & (Join-Path $QtRoot "bin\windeployqt.exe") --release --no-translations $AppTests | Out-Null
    $plat = Join-Path (Split-Path $AppTests) "platforms"
    New-Item -ItemType Directory -Force -Path $plat | Out-Null
    Copy-Item (Join-Path $QtRoot "plugins\platforms\qoffscreen.dll") $plat -Force
    Copy-Item "$OrtRoot\lib\*.dll", $DmlDll.FullName, $CvDll.FullName (Split-Path $AppTests) -Force
    if (-not $NoOcio) { Copy-Item (Get-OcioDll) (Split-Path $AppTests) -Force }
    $env:QT_QPA_PLATFORM = "offscreen"
    & $AppTests
    $code = $LASTEXITCODE
    Remove-Item Env:QT_QPA_PLATFORM
    if ($code -ne 0) { Fail "app tests (exit $code)" }
}

# ---------------------------------------------------------------------------
$Version = (Get-Item $App).VersionInfo.ProductVersion
if (-not $Version) { Fail "RUDRA.exe has no version resource" }
$Name = "RUDRA-$Version-windows-x64"
$Out = Join-Path $Repo "dist\beta\$Name"
if ($Isolated) {
    $Out = Join-Path $Repo ("dist\rehearsal\" + [guid]::NewGuid().ToString('N') + "\$Name")
}
if ($NoModels) {
    # A new staging parent for every analytic build: never replace a beta.
    $Out = Join-Path $Repo ("dist\analytic\" + [guid]::NewGuid().ToString('N') + "\$Name")
}
$Zip = "$Out.zip"
Say "Package $Name"
if (Test-Path $Out) { Remove-Item $Out -Recurse -Force }
if (Test-Path $Zip) { Remove-Item $Zip -Force }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
Copy-Item $App, $Cli $Out
# 26 Nov 2026: the OFX plug-in for Resolve and Nuke, beside the app: Help > Install the OFX plug-in copies it into the
# system's OFX folder (app/ofx_install.hpp). ofx\nuke: Nuke's toolbar icon.
$OfxBundle = Join-Path $Build "RUDRA.ofx.bundle"
if (-not (Test-Path (Join-Path $OfxBundle "Contents\Win64\RUDRA.ofx"))) { Fail "not built: $OfxBundle (rudra_ofx_plugin)" }
New-Item -ItemType Directory -Force -Path (Join-Path $Out "ofx\nuke") | Out-Null
Copy-Item $OfxBundle (Join-Path $Out "ofx") -Recurse -Force
Copy-Item native\ofx\nuke\* (Join-Path $Out "ofx\nuke") -Force
Invoke-Sign @((Join-Path $Out "RUDRA.exe"), (Join-Path $Out "rudra-native.exe"), (Join-Path $Out "ofx\RUDRA.ofx.bundle\Contents\Win64\RUDRA.ofx"))
# 20 Dec 2026: the After Effects and Premiere Pro plug-in, beside the app (adobe\RUDRA.aex), when it was built.
$Aex = Join-Path $Build "adobe\Release\RUDRA.aex"
if ($AdobeSdkDir -and $SkipBuild -and -not (Test-Path $Aex)) {
    Write-Host "No RUDRA.aex in $Build (built without the SDK): this package carries no After Effects and Premiere Pro plug-in"
} elseif ($AdobeSdkDir) {
    if (-not (Test-Path $Aex)) { Fail "not built: $Aex (rudra_adobe_plugin)" }
    New-Item -ItemType Directory -Force -Path (Join-Path $Out "adobe") | Out-Null
    Copy-Item $Aex (Join-Path $Out "adobe") -Force
    Invoke-Sign @((Join-Path $Out "adobe\RUDRA.aex"))
}
# Qt and its plugins beside the executables.
& (Join-Path $QtRoot "bin\windeployqt.exe") --release --no-translations (Join-Path $Out "RUDRA.exe")
if ($LASTEXITCODE -ne 0) { Fail "windeployqt" }
# The MSVC runtime from Visual Studio's own redistributable folder, so the
# package runs on a PC that never installed it (windeployqt --compiler-runtime
# needs VCINSTALLDIR, which only a Developer prompt sets).
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = if (Test-Path $vswhere) {
    & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $vsPath) { Fail "Visual Studio with the C++ tools not found (the MSVC runtime comes from it)" }
$crt = Get-ChildItem (Join-Path $vsPath "VC\Redist\MSVC") -Directory -ErrorAction SilentlyContinue |
       Where-Object { $_.Name -match "^\d+\." } | Sort-Object { [version]$_.Name } -Descending |
       ForEach-Object { Get-ChildItem (Join-Path $_.FullName "x64") -Directory -Filter "Microsoft.VC14*.CRT" -ErrorAction SilentlyContinue } |
       Select-Object -First 1
if (-not $crt) { Fail "no VC\Redist\MSVC\<version>\x64\Microsoft.VC14*.CRT under $vsPath" }
Copy-Item (Join-Path $crt.FullName "*.dll") $Out -Force
foreach ($d in @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll")) {
    if (-not (Test-Path (Join-Path $Out $d))) { Fail "$d missing from the package" }
}
Write-Host "MSVC runtime: $($crt.FullName)"
# ONNX Runtime and DirectML beside the exe: Windows' own older onnxruntime.dll
# in System32 would otherwise be loaded first.
Copy-Item "$OrtRoot\lib\*.dll", $DmlDll.FullName, $CvDll.FullName $Out -Force
if (-not $NoOcio) { Copy-Item (Get-OcioDll) $Out -Force }   # the learned ACES 2.0 engine's colour
if ($WithAcesEngine) {
    Say "The learned ACES 2.0 engine (its model is downloaded in the app)"
    $AcesDir = Join-Path $Repo "$AcesBuild\cli\Release"
    $AcesExe = Join-Path $AcesDir "rudra-native.exe"
    if (-not (Test-Path $AcesExe)) { Fail "no ACES engine at $AcesExe (run NATIVE_ACES_V2.ps1 first)" }
    Copy-Item $AcesExe $Out -Force   # the same commands as the analytic CLI, plus aces-v2 and aces-v2-serve
    Get-ChildItem $AcesDir -Filter "*.dll" | ForEach-Object {
        $dest = Join-Path $Out $_.Name
        if (-not (Test-Path $dest)) { Copy-Item $_.FullName $dest }
        elseif ((Get-FileHash $dest).Hash -ne (Get-FileHash $_.FullName).Hash) {
            Write-Host "  kept the app's $($_.Name) (the engine's differs)" -ForegroundColor Yellow
        }
    }
    if (-not $NoLibTorch) {
        if (-not (Test-Path $TorchPython)) { Fail "no $TorchPython for LibTorch's DLLs (or -NoLibTorch)" }
        $TorchLib = & $TorchPython -c "import torch, os; print(os.path.join(os.path.dirname(torch.__file__), 'lib'))"
        if (-not $TorchLib -or -not (Test-Path $TorchLib)) { Fail "torch\lib not found through $TorchPython" }
        Copy-Item (Join-Path $TorchLib "*.dll") $Out -Force
        Write-Host "LibTorch DLLs: $TorchLib"
    }
    Invoke-Sign @((Join-Path $Out "rudra-native.exe"))
}
$OutModels = Join-Path $Out "models"
New-Item -ItemType Directory -Force -Path $OutModels | Out-Null
if ($BundleModels) {
    Copy-Item "$Models\*" $OutModels -Recurse -Force
    Get-ChildItem $OutModels -Recurse -Include *.safetensors, *.config.json | Remove-Item -Force
}
Copy-Item LICENSE, NOTICE $Out
# 1.5 (8 Dec 2026, checklist row 64): the licence texts the components ask to travel with them, beside NOTICE
# (docs/licenses/README.md): Qt's LGPL and GPL 3 texts, ONNX Runtime's and DirectML's notices and DirectML's licence
# from their NuGet packages, and what the prebuilt opencv_world bundles (OpenCV's etc\licenses).
$OutLic = Join-Path $Out "licenses"
New-Item -ItemType Directory -Force -Path $OutLic | Out-Null
Copy-Item docs\licenses\* $OutLic
foreach ($l in @(@((Join-Path $OrtPkg "ThirdPartyNotices.txt"), "onnxruntime-ThirdPartyNotices.txt"),
                 @((Join-Path $DmlPkg "LICENSE.txt"), "DirectML-LICENSE.txt"),
                 @((Join-Path $DmlPkg "ThirdPartyNotices.txt"), "DirectML-ThirdPartyNotices.txt"))) {
    if (-not (Test-Path $l[0])) { Fail "no $($l[0]) for the package's licenses folder" }
    Copy-Item $l[0] (Join-Path $OutLic $l[1])
}
$CvLicenses = Join-Path $CvBuild "etc\licenses"
if (-not (Test-Path $CvLicenses)) { Fail "no $CvLicenses (OpenCV's bundled licences) for the package's licenses folder" }
Copy-Item $CvLicenses (Join-Path $OutLic "opencv") -Recurse
# 7 Nov 2026: the Python side of the AI fill (rudra/, config/, the bootstrap), no weights. The
# app finds it beside itself (genfill_job.cpp find_repo) and "Set up automatically" makes its
# own Python environment from it (scripts\genfill_bootstrap.ps1), so a package user needs no checkout.
$OutPy = Join-Path $Out "python"
New-Item -ItemType Directory -Force -Path $OutPy | Out-Null
foreach ($d in "rudra", "config") {
    # model_manifest.json too (29 Nov 2026): without it the AI fill setup refuses to download Wan ("does not pin").
    robocopy $d (Join-Path $OutPy $d) *.py model_manifest.json /S /XD __pycache__ /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { Fail "copying $d into the package" }
}
$global:LASTEXITCODE = 0
Copy-Item scripts\genfill_bootstrap.ps1, scripts\genfill_bootstrap.sh, scripts\genfill_constraints.txt $OutPy
# 1.3.2: AI fill's setup script is signed with the programs (a computer whose policy runs only signed scripts refused
# it); release.yml has SignPath sign it (.signpath/artifact-configurations/app.xml), a local -Sign run signtool.
Invoke-Sign @((Join-Path $OutPy "genfill_bootstrap.ps1"))
if (-not (Test-Path (Join-Path $OutPy "rudra\genfill\run.py"))) { Fail "the package has no python\rudra\genfill" }
if (-not (Test-Path (Join-Path $OutPy "rudra\genfill\model_manifest.json"))) { Fail "the package has no python\rudra\genfill\model_manifest.json" }
# The package has only rudra and config: a rudra module that imports tools\ fails in the app (1.3.1, AI fill).
$outside = Get-ChildItem (Join-Path $OutPy "rudra") -Recurse -Filter *.py | Select-String -Pattern "^\s*(from|import)\s+(tools|scripts|tests)\b"
if ($outside) { Fail ("python\rudra imports outside the package: " + (($outside | ForEach-Object { "$($_.Filename):$($_.LineNumber)" }) -join ", ")) }
if ($BundleModels -and $AllowNonCommercialWeights -and (Test-Path checkpoints\LICENSE)) { Copy-Item checkpoints\LICENSE (Join-Path $Out "LICENSE-weights") }
if ($NoModels) {
    "Analytic evaluation package. No model weights bundled. This is not commercial or legal clearance." |
        Set-Content -Encoding utf8 (Join-Path $Out "PACKAGE_MODE.txt")
    if (Get-ChildItem $OutModels -Force) { Fail "model-free package contains model files" }
}
if (Test-Path docs\READ_ME_FIRST.md) { Copy-Item docs\READ_ME_FIRST.md (Join-Path $Out "Read me first.md") }
# 1.2.5: what RUDRA sends over the network. The installer shows it as a page of its own (rudra.iss).
Copy-Item docs\PRIVACY.md (Join-Path $Out "PRIVACY.txt")
if (Test-Path docs\USER_GUIDE.md) { Copy-Item docs\USER_GUIDE.md (Join-Path $Out "User guide.md") }
if ($FfDir) {
    $OutFf = Join-Path $Out "ffmpeg"
    New-Item -ItemType Directory -Force -Path $OutFf | Out-Null
    Copy-Item (Join-Path $FfDir "bin\ffmpeg.exe"), (Join-Path $FfDir "bin\ffprobe.exe") $OutFf
    Copy-Item (Join-Path $FfDir "LICENSE") (Join-Path $OutFf "LICENSE.txt")
    if (Test-Path (Join-Path $FfDir "README.txt")) { Copy-Item (Join-Path $FfDir "README.txt") $OutFf }
    @(
        "ffmpeg $FfmpegVersion, the gyan.dev ""full"" build (https://www.gyan.dev/ffmpeg/builds/),",
        "unmodified, from https://github.com/GyanD/codexffmpeg/releases/tag/$FfmpegVersion",
        "(SHA-256 of the archive: $FfmpegSha256).",
        "",
        "It is licensed under the GNU GPL version 3 (LICENSE.txt). RUDRA runs it as a separate",
        "program and is not linked to it. Its source: https://ffmpeg.org/releases/ and the",
        "libraries listed in README.txt; FXTD Studios will also provide the corresponding source",
        "on request (https://github.com/FXTD-Studios/RUDRA/issues) for three years from this release."
    ) | Set-Content -Encoding utf8 (Join-Path $OutFf "SOURCE.txt")
}

if ($ExperimentalCodec12) {
    & (Join-Path $Repo "tools/codec12/stage.ps1") -Artifacts $ExperimentalCodec12 -Destination $OutFf
}

Say "Check the package runs from where it is"
$versionText = & (Join-Path $Out "rudra-native.exe") version
if ($LASTEXITCODE -ne 0 -or -not "$versionText".StartsWith("rudra-native $Version ")) {
    Fail "CLI and app versions differ: $versionText, expected $Version"
}
if ($BundleModels) {
    $pkg = Get-ChildItem $OutModels -Directory | Where-Object { Test-Path (Join-Path $_.FullName "manifest.json") } | Select-Object -First 1
    & (Join-Path $Out "rudra-native.exe") info $pkg.FullName | Out-Null
    if ($LASTEXITCODE -ne 0) { Fail "rudra-native in the package cannot read its model" }
}
if ($WithAcesEngine -or -not $NoOcio) {
    # On its own: PATH reduced to Windows' folders, so a DLL missing from the package shows here.
    $keepPath = $env:PATH
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    # The usage goes to stderr: under Windows PowerShell 5.1 with Stop, 2>&1 would end the script here.
    $keepEap = $ErrorActionPreference; $ErrorActionPreference = "Continue"
    $probe = (& (Join-Path $Out "rudra-native.exe") aces-v2 --help 2>&1 | Out-String)
    $probeRc = $LASTEXITCODE
    $ErrorActionPreference = $keepEap
    $env:PATH = $keepPath
    if ($probe -notmatch "usage: rudra-native aces-v2 <package>") {
        Fail ("the packaged ACES engine does not start on its own (exit {0}; -1073741515 = a DLL is missing)" -f $probeRc)
    }
    Write-Host "ACES engine starts on its own"
}
if ($FfDir) {
    & (Join-Path $Out "ffmpeg\ffmpeg.exe") -hide_banner -h encoder=prores_ks | Out-Null
    if ($LASTEXITCODE -ne 0) { Fail "the packaged ffmpeg does not run" }
}
$check = Join-Path $env:TEMP "rudra-theme-check.json"
$p = Start-Process -FilePath (Join-Path $Out "RUDRA.exe") -ArgumentList @("--theme-check", "`"$check`"") -WindowStyle Hidden -Wait -PassThru
if ($p.ExitCode -ne 0) { Fail "RUDRA.exe in the package does not start (exit $($p.ExitCode))" }
if ($NoModels) {
    & (Join-Path $PSScriptRoot "TEST_MODEL_FREE_PACKAGE.ps1") -Package $Out
}
if ($PublicRelease) {
    Say "No model weights in the public package"
    & $Python (Join-Path $Repo "tools\check_package_weights.py") $Out
    if ($LASTEXITCODE -ne 0) { Fail "the public package carries model weights" }
}

if ($NoArchive) {
    Write-Host "`nBuilt and checked, not archived: $Out" -ForegroundColor Green
    Write-Host "Next: scripts\PACKAGE_WINDOWS_ARCHIVE.ps1 -Package `"$Out`""
    exit 0
}

Say "ZIP"
Compress-Archive -Path $Out -DestinationPath $Zip -CompressionLevel Optimal
$hash = (Get-FileHash $Zip -Algorithm SHA256).Hash.ToLower()
"$hash  $Name.zip" | Set-Content -Encoding ascii "$Zip.sha256"
Write-Host "$hash  $Name.zip"

# ---------------------------------------------------------------------------
# The installer (Inno Setup 6): RUDRA-<version>-windows-x64-setup.exe, per-user
# by default, Start menu entry, uninstaller, the licence shown first.
if (-not $NoInstaller) {
    Say "Installer (Inno Setup)"
    $iscc = $null
    foreach ($c in @($InnoSetup, "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
                     "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe")) {
        if ($c -and (Test-Path $c)) { $iscc = $c; break }
    }
    if (-not $iscc) { $iscc = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source }
    if (-not $iscc) {
        # Not installed: the official installer, silently and for this user only
        # (no administrator prompt), into %LOCALAPPDATA%\Programs\Inno Setup 6.
        Write-Host "Inno Setup 6 not found; installing it for this user from jrsoftware.org"
        # The GitHub release asset: jrsoftware.org/download.php answers with an
        # HTML page, not the installer.
        $isExe = Join-Path $env:TEMP "innosetup-6.7.3.exe"
        Invoke-WebRequest -Uri "https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe" `
            -OutFile $isExe -UseBasicParsing
        # The installer is run, so it is checked first: the release asset's digest on GitHub (11 Nov 2026).
        $isGot = (Get-FileHash $isExe -Algorithm SHA256).Hash.ToLower()
        if ($isGot -ne "9c73c3bae7ed48d44112a0f48e66742c00090bdb5bef71d9d3c056c66e97b732") {
            Remove-Item $isExe -ErrorAction SilentlyContinue
            Fail "the Inno Setup download is not the expected file (SHA-256 $isGot): not run"
        }
        $head = [System.IO.File]::ReadAllBytes($isExe)[0..1]
        if ((Get-Item $isExe).Length -lt 1MB -or $head[0] -ne 0x4D -or $head[1] -ne 0x5A) {
            Fail "the Inno Setup download is not an installer ($isExe)"
        }
        Unblock-File $isExe
        $p = Start-Process -FilePath $isExe -ArgumentList @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER") -Wait -PassThru
        Remove-Item $isExe -ErrorAction SilentlyContinue
        $c = "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
        if ($p.ExitCode -eq 0 -and (Test-Path $c)) { $iscc = $c }
    }
    if (-not $iscc) {
        Fail "Inno Setup 6 not found and could not be installed (https://jrsoftware.org/isdl.php, or -NoInstaller for the ZIP alone)"
    }
    $iss = Join-Path $Repo "native\app\windows\rudra.iss"
    $installerMode = @(); if ($NoModels) { $installerMode = @('/DModelFreeEvaluation=1') }
    & $iscc /Q "/DAppVersion=$Version" "/DSourceDir=$Out" "/DOutputDir=$(Split-Path $Out)" @installerMode $iss
    if ($LASTEXITCODE -ne 0) { Fail "ISCC" }
    $Setup = Join-Path (Split-Path $Out) "$Name-setup.exe"
    if (-not (Test-Path $Setup)) { Fail "no installer at $Setup" }
    Invoke-Sign @($Setup)
    $sh = (Get-FileHash $Setup -Algorithm SHA256).Hash.ToLower()
    "$sh  $Name-setup.exe" | Set-Content -Encoding ascii "$Setup.sha256"
    Write-Host "$sh  $Name-setup.exe"
}
Write-Host "`nBuilt: $Zip"
if (-not $NoInstaller) { Write-Host "       $Setup" }
