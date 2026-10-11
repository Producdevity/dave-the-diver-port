#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d /opt/system/Tools/PortMaster ]; then
    controlfolder=/opt/system/Tools/PortMaster
elif [ -d /opt/tools/PortMaster ]; then
    controlfolder=/opt/tools/PortMaster
elif [ -d "$XDG_DATA_HOME/PortMaster" ]; then
    controlfolder="$XDG_DATA_HOME/PortMaster"
elif [ -d /mnt/SDCARD/Persistent/portmaster/PortMaster ]; then
    controlfolder=/mnt/SDCARD/Persistent/portmaster/PortMaster
else
    controlfolder=/roms/ports/PortMaster
fi

source "$controlfolder/control.txt"
[ -f "$controlfolder/mod_${CFW_NAME}.txt" ] && source "$controlfolder/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/davethediver"
if [ ! -d "$GAMEDIR" ] && [ -d "/$directory/davethediver" ]; then
    GAMEDIR="/$directory/davethediver"
fi
cd "$GAMEDIR" || exit 1
exec > >(tee "$GAMEDIR/log.txt") 2>&1
mkdir -p apk savedata

chmod +x dave-setup tools/setup
if [ -e gamedata.setup ] || ! ./dave-setup --check gamedata >/dev/null 2>&1; then
    export PATCHER_FILE="$GAMEDIR/tools/setup"
    export PATCHER_GAME="DAVE THE DIVER"
    export PATCHER_TIME="a few minutes"
    source "$controlfolder/utils/patcher.txt"
fi

if ./dave-setup --check gamedata && [ -f dave.aarch64 ]; then
    chmod +x dave.aarch64
    export HOME="$GAMEDIR/savedata"
    export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
    export MALLOC_ARENA_MAX=2
    $GPTOKEYB "dave.aarch64" &
    pm_platform_helper "./dave.aarch64"
    $TASKSET ./dave.aarch64 gamedata
else
    pm_message "Game setup is incomplete. Check log.txt."
fi
pm_finish
