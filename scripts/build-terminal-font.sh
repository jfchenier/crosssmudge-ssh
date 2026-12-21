#!/usr/bin/env bash
# Build the SSH Terminal's Nerd Font for the SD card.
#
# Downloads a Nerd Fonts release (default: JetBrains Mono, OFL-1.1), takes the
# "NL ... Mono" variant (no ligatures, every icon one cell wide) and converts
# its regular and bold styles to a .cpfont with the glyph ranges a terminal
# needs: Latin, box drawing, blocks, braille (btop and friends), Powerline and
# the Nerd Font icon ranges.
#
# Usage: scripts/build-terminal-font.sh [OUT_DIR] [FAMILY] [SMALL] [MEDIUM] [LARGE]
#   OUT_DIR  where to write the fonts (default: build/terminal-font)
#   FAMILY   Nerd Fonts release archive name (default: JetBrainsMono)
#   SMALL, MEDIUM, LARGE
#            point sizes at 150 dpi for the terminal's three text sizes
#            (default: 8, 10, 12; 8 gives 10 px cells = 80 columns in landscape)
#
# Writes terminal.cpfont (Small), terminal-medium.cpfont and
# terminal-large.cpfont. Copy them to /.crosssmudge/fonts/ on the SD card; only
# terminal.cpfont is needed, a missing size falls back to it. Needs python3
# with lib/EpdFont/scripts/requirements.txt installed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${1:-$ROOT/build/terminal-font}"
FAMILY="${2:-JetBrainsMono}"
SMALL="${3:-8}"
MEDIUM="${4:-10}"
LARGE="${5:-12}"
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

ARGS=(--regular "$REGULAR" --name terminal --sizes "$SMALL,$MEDIUM,$LARGE" --intervals "$INTERVALS"
  --output-dir "$WORK/out")
[[ -n "$BOLD" ]] && ARGS+=(--bold "$BOLD")
python3 "$ROOT/lib/EpdFont/scripts/fontconvert_sdcard.py" "${ARGS[@]}"

mkdir -p "$OUT_DIR"
cp "$WORK/out/terminal_${SMALL}.cpfont" "$OUT_DIR/terminal.cpfont"
cp "$WORK/out/terminal_${MEDIUM}.cpfont" "$OUT_DIR/terminal-medium.cpfont"
cp "$WORK/out/terminal_${LARGE}.cpfont" "$OUT_DIR/terminal-large.cpfont"
for lic in OFL.txt LICENSE LICENSE.txt; do
  [[ -f "$WORK/x/$lic" ]] && cp "$WORK/x/$lic" "$OUT_DIR/terminal-font-$lic"
done
echo "Wrote terminal.cpfont, terminal-medium.cpfont and terminal-large.cpfont to $OUT_DIR ($(basename "$REGULAR"))"
