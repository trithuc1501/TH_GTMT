#!/usr/bin/env bash
set -e

COMMANDER="/home/hairui/tools/SimplicityStudio_v5/developer/adapter_packs/commander/commander"
BUILD_DIR="/home/hairui/SimplicityStudio/v5_workspace/bt_soc_empty_4/GNU ARM v12.2.1 - Default"

if [ "${1:-}" = "boot" ]; then
  FW="$BUILD_DIR/bt_soc_empty_4.s37"
  echo "Flashing $FW (0x4000 - board co Gecko Bootloader)..."
else
  FW="$BUILD_DIR/bt_soc_empty_4_0x0000.s37"
  echo "Flashing $FW (0x0000 - mac dinh)..."
fi

"$COMMANDER" flash "$FW" --device EFR32MG21A020F1024IM32
"$COMMANDER" device reset --device EFR32MG21A020F1024IM32
echo "Done!"
