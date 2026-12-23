# Internal RC1 only. Never replace the standard ffmpeg or ffprobe.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Artifacts,
    [Parameter(Mandatory)][string]$Destination
)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $Artifacts 'rudra-12.exe'
$source = Join-Path $Artifacts 'ffmpeg-8.1.2.tar.xz'
function Assert-CodecFileHash([string]$File, [string]$Sha) {
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $File).Hash -ne $Sha) {
        throw "Unverified 12-bit encoder artifact $File"
    }
}
Assert-CodecFileHash $exe 'DB2D86E4CE20DB54ADDA7C3ED2B9F37965A717CD2CDDC1A6F8763D82E1AC528A'
Assert-CodecFileHash $source '464BEB5E7BF0C311E68B45AE2F04E9CC2AF88851ABB4082231742A74D97B524C'
Assert-CodecFileHash (Join-Path $PSScriptRoot 'ffmpeg-8.1.2.patch') 'B7A24D0E912A51E00702903B2396B9A873941C84B8146457C5FDD1FC242B8938'
Assert-CodecFileHash (Join-Path $PSScriptRoot 'build.sh') 'CFC4B425D91F4218B0E37A5FE488F8CB608B7758E304A73FC491C0E38488F485'
$notice = Join-Path $Destination 'rudra-12-source'
New-Item -ItemType Directory -Path $notice -Force | Out-Null
Copy-Item -LiteralPath $source -Destination $notice
foreach ($name in 'ffmpeg-8.1.2.patch','build.sh','verify.py','soak.py') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $notice
}
& tar.exe -xf $source -C $notice 'ffmpeg-8.1.2/COPYING.LGPLv2.1' 'ffmpeg-8.1.2/LICENSE.md'
if ($LASTEXITCODE) { throw 'Could not stage the FFmpeg license files' }
@'
The separate rudra-12.exe program is a modified build of FFmpeg 8.1.2.
The helper uses LGPL v2.1 or later. See ffmpeg-8.1.2/COPYING.LGPLv2.1.
FXTD Studios Research changed ProRes XQ and DNxHR encoding for 12-bit input
including 12-bit straight alpha in ProRes XQ, and corrected DNxHR MXF display height and YCbCr descriptors in December 2026.
The original archive, changes and build script are included in this folder.
Rebuild under Ubuntu with make, patch and the POSIX MinGW-w64 x86-64 toolchain.
bash build.sh ffmpeg-8.1.2.tar.xz rudra-12.exe
The unmodified ffmpeg.exe and ffprobe.exe have separate notices in the parent folder.
'@ | Set-Content -Encoding ascii (Join-Path $notice 'README.txt')
Copy-Item -LiteralPath $exe -Destination $Destination
Assert-CodecFileHash (Join-Path $Destination 'rudra-12.exe') (Get-FileHash -LiteralPath $exe).Hash
