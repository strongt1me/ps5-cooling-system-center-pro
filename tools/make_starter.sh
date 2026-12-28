#!/usr/bin/env bash
# Builds the two tiles for /data/homebrew:
#   starter/out/FAKE86921/  the full-screen app (tvapp/, built on ps5-homebrew-ui): starts the app when it is not running (the app ELF
#                           is embedded in eboot.bin) and shows cooling, games, jobs, settings, payloads and logs with the controller.
#                           Identity in tvapp/sce_sys/param.json.
#   starter/out/FAKE86922/  the browser tile (starter/browser/, a freestanding native title): starts the app when needed (ELF
#                           embedded as well) and opens the web UI in the console's browser. Identity in starter/browser/sce_sys.
# Both take the home-screen backgrounds from starter/sce_sys.
# Usage: tools/make_starter.sh [payload.elf]   (default: PS5_Cooling_Center.elf). Needs WSL (Ubuntu-26.04) with clang, clang-18,
# ninja and Python; ps5-native-tool is built with the full-screen app and used for both tiles; the first run fetches the pinned ps5-opengl SDK (tvapp/tools/fetch-opengl-sdk.sh checks its sha256).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PAYLOAD="${1:-$ROOT/PS5_Cooling_Center.elf}"
DISTRO="${PS5TM_WSL_DISTRO:-Ubuntu-26.04}"
wsl_path() { cygpath -u "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")" | sed 's#^/\([a-z]\)/#/mnt/\1/#'; }
WROOT="$(cygpath -u "$ROOT" | sed 's#^/\([a-z]\)/#/mnt/\1/#')"
WPAYLOAD="$(wsl_path "$PAYLOAD")"
rm -rf "$ROOT/starter/out"

# full-screen tile
sed -i 's/\r$//' "$ROOT/tools/tvapp-build.sh"
MSYS_NO_PATHCONV=1 wsl -d "$DISTRO" -- bash "$WROOT/tools/tvapp-build.sh" "$WROOT" "$WPAYLOAD" "$WROOT/starter/out/FAKE86921"

# browser tile
B="$ROOT/starter/browser"
cp "$PAYLOAD" "$B/payload.elf"
sed -i 's/\r$//' "$B/build_title.sh"
MSYS_NO_PATHCONV=1 wsl -d "$DISTRO" -- bash -c "PS5_PAYLOAD_SDK='$WROOT/PS5_PAYLOAD_SDK' bash '$WROOT/starter/browser/build_title.sh'" | tail -2
OUT="$ROOT/starter/out/FAKE86922"
mkdir -p "$OUT/sce_sys" "$OUT/sce_module"
cp "$B/eboot.bin" "$OUT/eboot.bin"
cp "$B/sce_module/libc.prx" "$OUT/sce_module/"
cp "$B/sce_sys/param.json" "$B/sce_sys/icon0.png" "$ROOT/starter/sce_sys/pic0.png" "$ROOT/starter/sce_sys/pic1.png" "$OUT/sce_sys/"

# The background the home screen shows while a tile is selected (pic0) or starting (pic1) is read as BC7 DDS, 3840x2160 (a pic0.png
# beside it is not used). Made from starter/sce_sys/pic0.png here instead of being kept in the repository: 8 MB each, the same picture.
DDS="$(mktemp)"
python "$ROOT/tools/png_to_bc7_dds.py" "$ROOT/starter/sce_sys/pic0.png" "$DDS"
for t in FAKE86921 FAKE86922; do
  cp "$DDS" "$ROOT/starter/out/$t/sce_sys/pic0.dds"
  cp "$DDS" "$ROOT/starter/out/$t/sce_sys/pic1.dds"
done
rm -f "$DDS"

# Dump Forge (the engine of the format "FPKG (Debug-.pkg)") is in the app ELF itself since 21.11.2026 (src/dumpforge.c, tools/gen_zstd_blob.py, 9.0 MiB as
# a zstd frame), and so in the ELF of each tile: the tiles no longer bring a copy in their own folder dumpforge/ (it was 17.7 MiB in each). Since
# 27.12.2026 the app no longer looks in that folder: only the built-in program is started, a file an older build left there is not read.

for t in FAKE86921 FAKE86922; do echo "ok: starter/out/$t"; ls -l "$ROOT/starter/out/$t/eboot.bin"; done
