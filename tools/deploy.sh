#!/bin/sh
set -eu

HOST=${1:?usage: deploy.sh <ssh-host> <portmaster-archive>}
ARCHIVE=${2:?usage: deploy.sh <ssh-host> <portmaster-archive>}
case "$HOST" in -*) echo "Invalid SSH host" >&2; exit 1 ;; esac
[ -f "$ARCHIVE" ] || { echo "Archive not found: $ARCHIVE" >&2; exit 1; }
name=$(basename -- "$ARCHIVE")
case "$name" in
    *[!a-zA-Z0-9._-]*|.*) echo "Invalid archive name: $name" >&2; exit 1 ;;
    *.zip) ;;
    *) echo "Expected a PortMaster zip archive" >&2; exit 1 ;;
esac

remote_dir=$(ssh "$HOST" 'for path in \
    /opt/system/Tools/PortMaster/autoinstall \
    /opt/tools/PortMaster/autoinstall \
    "$HOME/.local/share/PortMaster/autoinstall" \
    /mnt/mmc/MUOS/PortMaster/autoinstall \
    /mnt/mmc/ports/autoinstall \
    /mnt/SDCARD/Persistent/portmaster/PortMaster/autoinstall \
    /roms/ports/PortMaster/autoinstall \
    /userdata/roms/ports/autoinstall; do
    if [ -d "$path" ]; then printf "%s\n" "$path"; exit 0; fi
done
exit 1') || { echo "PortMaster autoinstall directory not found" >&2; exit 1; }
case "$remote_dir" in
    /*/autoinstall) ;;
    *) echo "Invalid autoinstall path" >&2; exit 1 ;;
esac
case "$remote_dir" in
    *[!a-zA-Z0-9/._-]*) echo "Unsupported characters in autoinstall path" >&2; exit 1 ;;
esac

scp -q -- "$ARCHIVE" "$HOST:$remote_dir/.$name.tmp"
ssh "$HOST" sh -s "$remote_dir" "$name" <<'REMOTE'
set -eu
chmod 644 "$1/.$2.tmp"
mv "$1/.$2.tmp" "$1/$2"
REMOTE
printf 'Queued %s:%s/%s\nOpen PortMaster from the frontend to install it.\n' "$HOST" "$remote_dir" "$name"
