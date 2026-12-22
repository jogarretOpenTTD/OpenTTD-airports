#!/bin/sh
# Build the showcase save: make_showcase.sh <openttd binary> <output .sav> [ticks]
# Generates a flat 256x256 map (seed 21) with more and larger towns, cargodist for passengers and mail,
# planes at half speed, builds showcase.scr, runs it headless for a while so a departure wave is about
# to leave, then saves on exit.
set -e
BIN=$(readlink -f "$1"); OUT=$(readlink -f "$2"); TICKS=${3:-7400}
HERE=$(dirname "$(readlink -f "$0")")
SCRIPTS="$HOME/.local/share/openttd/scripts"
mkdir -p "$SCRIPTS"
TMP=$(mktemp -d)
[ -f "$SCRIPTS/game_start.scr" ] && cp "$SCRIPTS/game_start.scr" "$TMP/game_start.bak"
{ echo "script $TMP/console.log"; grep -v '^#' "$HERE/showcase.scr"; echo script; } > "$SCRIPTS/game_start.scr"
sed -e 's/^map_x = .*/map_x = 8/' -e 's/^map_y = .*/map_y = 8/' \
    -e 's/^industry_density = .*/industry_density = 0/' -e 's/^terrain_type = .*/terrain_type = 0/' \
    -e 's/^quantity_sea_lakes = .*/quantity_sea_lakes = 0/' -e 's/^number_towns = .*/number_towns = 3/' \
    -e 's/^larger_towns = .*/larger_towns = 2/' -e 's/^initial_city_size = .*/initial_city_size = 3/' \
    -e 's/^distribution_pax = .*/distribution_pax = 2/' -e 's/^distribution_mail = .*/distribution_mail = 1/' \
    -e 's/^plane_speed = .*/plane_speed = 2/' -e 's/^station_spread = .*/station_spread = 64/' \
    -e 's/^terraform_frame_burst = .*/terraform_frame_burst = 32768/' -e 's/^clear_frame_burst = .*/clear_frame_burst = 32768/' \
    -e 's/^autosave_on_exit = .*/autosave_on_exit = true/' "$HOME/.config/openttd/openttd.cfg" > "$TMP/openttd.cfg"
(cd "$(dirname "$BIN")" && "$BIN" -c "$TMP/openttd.cfg" -v "null:ticks=$TICKS" -s null -m null -g -G 21 > "$TMP/run.log" 2>&1)
grep -E "^(Failed|No player|Buying failed|Refit failed|Classic airport failed)" "$TMP/console.log" | grep -v "already flat" && echo "setup problems, see above" >&2
cp "$TMP/save/autosave/exit.sav" "$OUT"
if [ -f "$TMP/game_start.bak" ]; then cp "$TMP/game_start.bak" "$SCRIPTS/game_start.scr"; else rm -f "$SCRIPTS/game_start.scr"; fi
rm -rf "$TMP"
echo "Saved $OUT"
