#!/usr/bin/env bash
set -euo pipefail

# Portable flash script for EFR32MG21 (BRD4180B)
# Usage:
#   bash flash.sh                  # Auto-detect 0x0000 firmware & Simplicity Commander
#   bash flash.sh boot             # Auto-detect 0x4000 firmware (board with Gecko Bootloader)
#   bash flash.sh /path/to/fw.s37  # Flash a specific firmware file directly
# Optional env overrides:
#   COMMANDER=/path/to/commander  BUILD_DIR=/path/to/build  DEVICE=EFR32MG21A020F1024IM32

DEVICE="${DEVICE:-EFR32MG21A020F1024IM32}"
ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"

find_commander() {
  if [ -n "${COMMANDER:-}" ] && [ -x "$COMMANDER" ]; then
    echo "$COMMANDER"
    return 0
  fi
  if command -v commander >/dev/null 2>&1; then
    command -v commander
    return 0
  fi

  local candidates=(
    "$HOME/.silabs/slt/installs/archive/commander/commander"
    "$HOME/SimplicityStudio_v5/developer/adapter_packs/commander/commander"
    "$HOME/tools/SimplicityStudio_v5/developer/adapter_packs/commander/commander"
    "$HOME/.silabs/slt/installs/conan/p/"*"/p/commander"
    "/opt/SimplicityStudio_v5/developer/adapter_packs/commander/commander"
    "/Applications/Simplicity Studio.app/Contents/Eclipse/developer/adapter_packs/commander/commander"
    "/c/SiliconLabs/SimplicityStudio/v5/developer/adapter_packs/commander/commander.exe"
  )
  local c
  for c in "${candidates[@]}"; do
    if [ -x "$c" ]; then
      echo "$c"
      return 0
    fi
  done
  return 1
}

find_firmware() {
  local mode="${1:-}"
  if [ -n "$mode" ] && [ "$mode" != "boot" ] && [ -f "$mode" ]; then
    echo "$mode"
    return 0
  fi

  local search_dirs=()
  [ -n "${BUILD_DIR:-}" ] && search_dirs+=("$BUILD_DIR")
  search_dirs+=(
    "$ROOT_DIR/firmware/build"
    "$HOME/SimplicityStudio/v6_workspace"
    "$HOME/SimplicityStudio/v5_workspace"
  )

  local pattern="*.s37"
  if [ "$mode" != "boot" ]; then
    # Prefer *_0x0000.s37 when not using bootloader
    local d found
    for d in "${search_dirs[@]}"; do
      [ -d "$d" ] || continue
      found="$(find "$d" -maxdepth 4 -type f -name '*_0x0000.s37' 2>/dev/null | head -n 1 || true)"
      if [ -n "$found" ]; then
        echo "$found"
        return 0
      fi
    done
  fi

  local d found
  for d in "${search_dirs[@]}"; do
    [ -d "$d" ] || continue
    found="$(find "$d" -maxdepth 4 -type f -name "$pattern" ! -name '*_0x0000.s37' 2>/dev/null | head -n 1 || true)"
    if [ -n "$found" ]; then
      echo "$found"
      return 0
    fi
  done
  return 1
}

CMD_BIN="$(find_commander || true)"
if [ -z "$CMD_BIN" ]; then
  echo "[ERR] Khong tim thay Simplicity Commander ('commander')." >&2
  echo "      Hay cai Simplicity Studio hoac truyen bien moi truong:" >&2
  echo "      COMMANDER=/duong/dan/commander bash flash.sh" >&2
  exit 1
fi

FW="${FW:-$(find_firmware "${1:-}" || true)}"
if [ -z "$FW" ] || [ ! -f "$FW" ]; then
  echo "[ERR] Khong tim thay file firmware (.s37)." >&2
  echo "      Hay build trong Simplicity Studio truoc, hoac chi dinh truc tiep:" >&2
  echo "      bash flash.sh /duong/dan/toi/firmware.s37" >&2
  exit 1
fi

echo "Using commander: $CMD_BIN"
echo "Flashing $FW to $DEVICE..."
"$CMD_BIN" flash "$FW" --device "$DEVICE"
"$CMD_BIN" device reset --device "$DEVICE"
echo "Done!"
