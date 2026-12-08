# fix-jni-junctions.ps1
# Recreates Windows directory junctions in android-project/jni/ so that
# ndk-build can find the contrib libraries.
#
# Git on Windows stores repository symlinks as plain text files; this script
# replaces them with real Windows directory junctions (no special permissions
# required — works without Developer Mode or Administrator rights).
#
# Called by 'make ANDROID=N android' via the android-jni-symlinks target.

param()
$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$jniDir    = Join-Path $scriptDir "jni"
$contribDir = (Resolve-Path (Join-Path $scriptDir "..\contrib")).Path

function Make-Junction {
    param([string]$name, [string]$relTarget)

    $linkPath   = Join-Path $jniDir $name
    $targetPath = (Resolve-Path (Join-Path $scriptDir $relTarget)).Path

    # Remove old entry (text file, dead symlink, or existing junction).
    if (Test-Path $linkPath) {
        $item = Get-Item $linkPath -Force
        if ($item.LinkType -eq "Junction") {
            # Remove junction without deleting the target contents.
            [System.IO.Directory]::Delete($linkPath, $false)
        } else {
            Remove-Item $linkPath -Force -Recurse -ErrorAction SilentlyContinue
        }
    }

    # Create directory junction (no elevated permissions needed).
    New-Item -ItemType Junction -Path $linkPath -Target $targetPath -Force | Out-Null
    Write-Host "  [junction] $name -> $targetPath"
}

Make-Junction "SDL2"       "..\contrib\sdl2"
Make-Junction "SDL2_image" "..\contrib\sdl2-image"
Make-Junction "SDL2_mixer" "..\contrib\sdl2-mixer"
Make-Junction "freetype"   "..\contrib\freetype"
Make-Junction "mikmod"     "..\contrib\sdl2-mixer\external\libmikmod-3.1.12"
Make-Junction "pcre"       "..\contrib\pcre"
Make-Junction "smpeg"      "..\contrib\sdl2-mixer\external\smpeg2-2.0.0"
Make-Junction "sqlite"     "..\contrib\sqlite"
Make-Junction "webp"       "..\contrib\sdl2-image\external\libwebp-0.3.0"
Make-Junction "zlib"       "..\contrib\zlib"

Make-Junction "lua"        "..\contrib\lua"

Write-Host "JNI junctions OK"
