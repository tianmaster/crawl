#!/bin/bash
# fix-jni-symlinks.sh — Recreate JNI directory links for Windows Android builds.
#
# On Windows, Git stores repository symlinks as plain text files.
# ndk-build requires real directory entries.  This script tries three methods:
#
#   1. POSIX symlink via ln -s          (needs Developer Mode or Admin)
#   2. PowerShell New-Item Junction     (needs NO special permissions -- preferred fallback)
#   3. cmd mklink /J                    (backup for method 2)
#
# Called automatically by 'make ANDROID=N android'.
# May also be run manually: bash source/android-project/fix-jni-symlinks.sh

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
JNI="$SCRIPT_DIR/jni"

# fix <link-name> <relative-target-from-android-project-dir>
fix() {
    local name="$1"
    local rel_target="$2"

    # Resolve absolute path of target.
    # The relative target is anchored from the JNI directory (where the link lives),
    # not from SCRIPT_DIR — this matches how ndk-build follows symlinks at runtime.
    local abs_target
    abs_target="$(cd "$JNI/$rel_target" 2>/dev/null && pwd)"
    if [ -z "$abs_target" ]; then
        echo "ERROR: contrib target not found: $JNI/$rel_target" >&2
        return 1
    fi

    local link_path="$JNI/$name"

    # Remove old entry (text file, dead symlink, old junction, etc.)
    # Use Windows rmdir for junction removal, then rm for file.
    local win_link
    win_link="$(cygpath -w "$link_path")"
    cmd //c "if exist \"${win_link}\\*\" (rmdir \"${win_link}\") else (del /f /q \"${win_link}\" 2>nul)" > /dev/null 2>&1 || true
    rm -rf "$link_path" 2>/dev/null || true

    # --- Method 1: POSIX symlink (Developer Mode / Admin) ---
    if ln -s "$rel_target" "$link_path" 2>/dev/null; then
        echo "  [symlink]  $name -> $rel_target"
        return 0
    fi

    # --- Method 2: PowerShell junction (no permissions needed) ---
    local win_target
    win_target="$(cygpath -w "$abs_target")"
    local ps_cmd="New-Item -ItemType Junction -Path '${win_link}' -Target '${win_target}' -Force | Out-Null"
    if powershell.exe -NoProfile -NonInteractive -Command "$ps_cmd" > /dev/null 2>&1; then
        echo "  [junction] $name -> $win_target"
        return 0
    fi

    # --- Method 3: cmd mklink /J ---
    if cmd //c mklink //J "${win_link}" "${win_target}" > /dev/null 2>&1; then
        echo "  [junction] $name -> $win_target (cmd)"
        return 0
    fi

    echo "ERROR: all methods failed for $name" >&2
    return 1
}

fix SDL2       ../../contrib/sdl2
fix SDL2_image ../../contrib/sdl2-image
fix SDL2_mixer ../../contrib/sdl2-mixer
fix freetype   ../../contrib/freetype
fix mikmod     ../../contrib/sdl2-mixer/external/libmikmod-3.1.12
fix pcre       ../../contrib/pcre
fix smpeg      ../../contrib/sdl2-mixer/external/smpeg2-2.0.0
fix sqlite     ../../contrib/sqlite
fix webp       ../../contrib/sdl2-image/external/libwebp-0.3.0
fix zlib       ../../contrib/zlib

fix lua        ../../contrib/lua

echo "JNI links OK"
