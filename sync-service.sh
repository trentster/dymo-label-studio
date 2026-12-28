#!/usr/bin/env bash
set -euo pipefail

SRC="$(cd "$(dirname "$0")" && pwd)"
DST="$HOME/.dymo-studio"
LABEL="com.dymo-studio.server"
PLIST_TMPL="$SRC/launchd/com.dymo-studio.server.plist.template"
PLIST_DST="$HOME/Library/LaunchAgents/${LABEL}.plist"
UID_NUM="$(id -u)"

mkdir -p "$DST/logs" "$DST/fonts" "$DST/icons"

# Recompile native IOKit USB helper if missing or source is newer
if [[ ! -x "$SRC/dymo_usb" || "$SRC/dymo_usb.c" -nt "$SRC/dymo_usb" ]]; then
  clang -O2 -Wall -o "$SRC/dymo_usb" "$SRC/dymo_usb.c" -framework IOKit -framework CoreFoundation
fi

cp -f "$SRC/dymo_usb" "$DST/dymo_usb"
cp -f "$SRC/dymo_server.py" "$DST/dymo_server.py"
cp -f "$SRC/index.html" "$DST/index.html"
rsync -a --delete "$SRC/fonts/" "$DST/fonts/"
rsync -a --delete "$SRC/icons/" "$DST/icons/"

# Migrate saved_labels.json only on first install (never overwrite live saved labels!)
if [[ ! -f "$DST/saved_labels.json" && -f "$SRC/saved_labels.json" ]]; then
  cp "$SRC/saved_labels.json" "$DST/saved_labels.json"
fi

mkdir -p "$(dirname "$PLIST_DST")"
sed "s|__HOME__|${HOME}|g" "$PLIST_TMPL" > "$PLIST_DST"
plutil -lint "$PLIST_DST"
chmod 644 "$PLIST_DST"

launchctl bootout "gui/${UID_NUM}/${LABEL}" 2>/dev/null || true
sleep 2
launchctl bootstrap "gui/${UID_NUM}" "$PLIST_DST"

for _ in $(seq 1 25); do
  if curl -sS "http://127.0.0.1:8750/api/status" >/dev/null 2>&1; then
    echo "${LABEL} is live at http://127.0.0.1:8750"
    exit 0
  fi
  sleep 0.2
done

echo "WARNING: Service did not respond on :8750 within 5s. Check $DST/logs/studio.err.log" >&2
exit 1
