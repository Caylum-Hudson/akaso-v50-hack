#!/bin/bash
# Double-click on macOS to convert all AKASO V50 Pro CinemaRAW (.RVD) clips
# on this SD card into FULL-RES 4320x2416 Apple ProRes 422 HQ (.mov) videos
# directly alongside the originals on the SD card!
set -e
SD_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="/Users/caylumhud/.t3/projects/akaso-v50-hack"
PY="$REPO/.venv/bin/python3"

echo "============================================================"
echo "  AKASO V50 Pro Open CinemaRAW -> Full-Res ProRes 422 HQ"
echo "  SD Card: $SD_DIR"
echo "============================================================"

shopt -s nullglob
FOUND=0
for rvd in "$SD_DIR"/*.RVD "$SD_DIR"/*.rvd; do
    FOUND=1
    base="$(basename "$rvd" .RVD)"
    base="$(basename "$base" .rvd)"
    mov="$SD_DIR/${base}.mov"
    if [ -f "$mov" ]; then
        echo "[SKIP] ${base}.mov already exists."
        continue
    fi
    echo ""
    echo "[CONVERTING] $rvd -> $mov (Full-Res 4320x2416 Apple ProRes 422 HQ)..."
    tmp_dir="$(mktemp -d)"
    "$PY" "$REPO/tools/decode_rvd.py" "$rvd" --out-dir "$tmp_dir" --mov-out "$mov"
    rm -rf "$tmp_dir"
    echo "[DONE] Ready to watch: $mov"
done

if [ "$FOUND" -eq 0 ]; then
    echo "No .RVD clips found on $SD_DIR."
fi
echo ""
echo "All done! You can close this window."
