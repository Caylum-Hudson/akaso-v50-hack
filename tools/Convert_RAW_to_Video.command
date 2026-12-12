#!/bin/bash
# Double-click on macOS to convert all AKASO V50 Pro Open CinemaRAW (.RVD) clips
# in this folder (or on an SD card) into full-resolution Apple ProRes 422 HQ (.mov)
# videos directly alongside the originals.
#
# If you copy this script onto an SD card root, set AKASO_V50_REPO to your local
# clone path (or keep this script inside <repo>/tools/ and pass the SD card path).
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TARGET_DIR="${1:-$SCRIPT_DIR}"

if [ -n "${AKASO_V50_REPO:-}" ]; then
    REPO="$AKASO_V50_REPO"
elif [ -f "$SCRIPT_DIR/decode_rvd.py" ]; then
    REPO="$(cd "$SCRIPT_DIR/.." && pwd)"
elif [ -f "$SCRIPT_DIR/tools/decode_rvd.py" ]; then
    REPO="$SCRIPT_DIR"
else
    echo "Error: Could not locate tools/decode_rvd.py."
    echo "Run this script from the repository, or set AKASO_V50_REPO=/path/to/akaso-v50-hack."
    exit 1
fi

if [ -x "$REPO/.venv/bin/python3" ]; then
    PY="$REPO/.venv/bin/python3"
else
    PY="$(command -v python3)"
fi

echo "============================================================"
echo "  AKASO V50 Pro Open CinemaRAW -> Full-Res ProRes 422 HQ"
echo "  Source Folder: $TARGET_DIR"
echo "============================================================"

shopt -s nullglob
FOUND=0
for rvd in "$TARGET_DIR"/*.RVD "$TARGET_DIR"/*.rvd; do
    FOUND=1
    base="$(basename "$rvd" .RVD)"
    base="$(basename "$base" .rvd)"
    mov="$TARGET_DIR/${base}.mov"
    if [ -f "$mov" ]; then
        echo "[SKIP] ${base}.mov already exists."
        continue
    fi
    echo ""
    echo "[CONVERTING] $rvd -> $mov (Full-Res Apple ProRes 422 HQ)..."
    tmp_dir="$(mktemp -d)"
    "$PY" "$REPO/tools/decode_rvd.py" "$rvd" --out-dir "$tmp_dir" --mov-out "$mov"
    rm -rf "$tmp_dir"
    echo "[DONE] Ready to watch: $mov"
done

if [ "$FOUND" -eq 0 ]; then
    echo "No .RVD clips found in $TARGET_DIR."
fi
echo ""
echo "All done! You can close this window."
