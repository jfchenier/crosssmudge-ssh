#!/usr/bin/env bash
# Build the SSH Terminal's Nerd Font for the SD card.
#
# Downloads a Nerd Fonts release (default: JetBrains Mono, OFL-1.1), takes the
# "NL ... Mono" variant (no ligatures, every icon one cell wide) and converts
# its regular and bold styles to a .cpfont with the glyph ranges a terminal
# needs: Latin, box drawing, blocks, braille (btop and friends), Powerline and
# the Nerd Font icon ranges.
#
# Usage: scripts/build-terminal-font.sh [OUT_DIR] [FAMILY] [SIZE]
#   OUT_DIR  where to write terminal.cpfont (default: build/terminal-font)
#   FAMILY   Nerd Fonts release archive name (default: JetBrainsMono)
#   SIZE     point size at 150 dpi; 8 gives 10 px cells = 80 columns (default: 8)
#
# Copy OUT_DIR/terminal.cpfont to /.crosssmudge/fonts/terminal.cpfont on the SD
# card. Needs python3 with lib/EpdFont/scripts/requirements.txt installed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${1:-$ROOT/build/terminal-font}"
FAMILY="${2:-JetBrainsMono}"
SIZE="${3:-8}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

curl -fsSL -o "$WORK/font.tar.xz" \
  "https://github.com/ryanoasis/nerd-fonts/releases/latest/download/${FAMILY}.tar.xz"
mkdir -p "$WORK/x"
tar -xJf "$WORK/font.tar.xz" -C "$WORK/x"

pick() {
  # Prefer the no-ligature Mono build, then any Mono build.
  local style="$1" f
  for f in "$WORK"/x/*NLNerdFontMono-"$style".ttf "$WORK"/x/*NerdFontMono-"$style".ttf; do
    [[ -f "$f" ]] && { echo "$f"; return; }
  done
}
REGULAR="$(pick Regular)"
BOLD="$(pick Bold)"
[[ -n "$REGULAR" ]] || { echo "No *NerdFontMono-Regular.ttf in ${FAMILY}.tar.xz" >&2; exit 1; }

INTERVALS="builtin,symbols"
INTERVALS+=",(0x2300-0x23FF)"    # misc technical (IEC power symbols, clocks)
INTERVALS+=",(0x2580-0x259F)"    # block elements
INTERVALS+=",(0x2800-0x28FF)"    # braille, used for graphs
INTERVALS+=",(0x2B00-0x2BFF)"    # misc symbols and arrows
INTERVALS+=",(0xE000-0xF8FF)"    # private use: Powerline, Devicons, Font Awesome, Codicons, ...
INTERVALS+=",(0xF0000-0xF1AFF)"  # Material Design icons

ARGS=(--regular "$REGULAR" --name terminal --sizes "$SIZE" --intervals "$INTERVALS" --output-dir "$WORK/out")
[[ -n "$BOLD" ]] && ARGS+=(--bold "$BOLD")
python3 "$ROOT/lib/EpdFont/scripts/fontconvert_sdcard.py" "${ARGS[@]}"

mkdir -p "$OUT_DIR"
cp "$WORK/out/terminal_${SIZE}.cpfont" "$OUT_DIR/terminal.cpfont"
for lic in OFL.txt LICENSE LICENSE.txt; do
  [[ -f "$WORK/x/$lic" ]] && cp "$WORK/x/$lic" "$OUT_DIR/terminal-font-$lic"
done
echo "Wrote $OUT_DIR/terminal.cpfont ($(basename "$REGULAR"))"
