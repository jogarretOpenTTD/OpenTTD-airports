#!/bin/sh
# Build the showcase save: make_showcase.sh <openttd binary> <output .sav> [ticks]
# Runs the showcase layout headless for a while so aircraft are on the move, then saves on exit.
set -e
BIN=$(readlink -f "$1"); OUT=$(readlink -f "$2"); TICKS=${3:-3000}
HERE=$(dirname "$(readlink -f "$0")")
SCRIPTS="$HOME/.local/share/openttd/scripts"; 
mkdir -p "$SCRIPTS"
TMP=$(mktemp -d)
[ -f "$SCRIPTS/game_start.scr" ] && cp "$SCRIPTS/game_start.scr" "$TMP/game_start.bak"
{ echo "script $TMP/console.log"; grep -v '^#' "$HERE/showcase.scr"; echo script; } > "$SCRIPTS/game_start.scr"
sed -e 's/^map_x = .*/map_x = 7/' -e 's/^map_y = .*/map_y = 8/' -e 's/^industry_density = .*/industry_density = 0/' \
    -e 's/^autosave_on_exit = .*/autosave_on_exit = true/' "$HOME/.config/openttd/openttd.cfg" > "$TMP/openttd.cfg"

(cd "$(dirname "$BIN")" && "$BIN" -c "$TMP/openttd.cfg" -v "null:ticks=$TICKS" -s null -m null -g -G 4242 > "$TMP/run.log" 2>&1)
grep -E "^(Failed|No player|Buying failed|Refit failed)" "$TMP/console.log" | grep -v "already flat" && echo "setup problems, see above" >&2
cp "$TMP/save/autosave/exit.sav" "$OUT"
if [ -f "$TMP/game_start.bak" ]; then cp "$TMP/game_start.bak" "$SCRIPTS/game_start.scr"; else rm -f "$SCRIPTS/game_start.scr"; fi
rm -rf "$TMP"
echo "Saved $OUT"
