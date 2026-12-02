#!/usr/bin/env bash
# Upscale dumped textures 4x with Real-ESRGAN. The game loads textures_hd/<name>.png in place of the texture
# with the same content hash.
#
#   tools/textures/upscale_textures.sh          # all three steps, 2D art (text, icons, HUD)
#   tools/textures/upscale_textures.sh prep     # split colour and transparency (needs ImageMagick)
#   tools/textures/upscale_textures.sh ai       # run Real-ESRGAN on both (needs the GPU; run on the PC itself)
#   tools/textures/upscale_textures.sh merge    # join them again into textures_hd (needs ImageMagick)
#   SET=3d tools/textures/upscale_textures.sh ai   # the same for 3D textures (fighters, ring, crowd)
#
# 2D art uses the line-art model (realesrgan-x4plus-anime); 3D textures use the general one (realesrgan-x4plus),
# which keeps skin and cloth from looking painted. MODEL=... overrides either.
# Colour and transparency are upscaled separately because most text is plain white with the letter
# shapes held only in the transparency channel, which Real-ESRGAN would otherwise just stretch.
# Each image also gets an 8-pixel border (its own edge pixels repeated) that is cut off again afterwards:
# without it the upscaler draws a thin line along the edge of any letter that touches its image's border.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SET="${SET:-2d}"
IN="$ROOT/textures_dump/$SET"
OUT="$ROOT/textures_hd"
if [[ "$SET" == 3d ]]; then
  WORK="$ROOT/textures_hd_work3d"; MODEL="${MODEL:-realesrgan-x4plus}"
else
  WORK="$ROOT/textures_hd_work"; MODEL="${MODEL:-realesrgan-x4plus-anime}"
fi
STEP="${1:-all}"
PAD=8
IM="$(command -v magick || command -v convert || true)"

prep() {
  [[ -d "$IN" ]] || { echo "nothing dumped in $IN (run the game with PS2X_TEX_DUMP=1 first)"; exit 1; }
  [[ -n "$IM" ]] || { echo "ImageMagick not found"; exit 1; }
  mkdir -p "$WORK/rgb" "$WORK/a"
  for f in "$IN"/*.png; do
    n="$(basename "$f")"
    [[ -f "$WORK/a/$n" ]] && continue
    read -r w h < <("$IM" "$f" -format "%w %h\n" info:)
    vp="$((w + 2 * PAD))x$((h + 2 * PAD))-$PAD-$PAD"
    "$IM" "$f" -alpha off -define distort:viewport="$vp" -virtual-pixel Edge -filter point -distort SRT 0 +repage "PNG24:$WORK/rgb/$n"
    "$IM" "$f" -alpha extract -define distort:viewport="$vp" -virtual-pixel Edge -filter point -distort SRT 0 +repage \
      -colorspace sRGB -type TrueColor "PNG24:$WORK/a/$n"
  done
  echo "==> prepared $(ls "$WORK/rgb" | wc -l) textures"
}

ai() {
  [[ -d "$WORK/rgb" ]] || { echo "run the prep step first"; exit 1; }
  mkdir -p "$WORK/rgb4" "$WORK/a4"
  cd "$ROOT/tools/realesrgan"
  echo "==> upscaling $(ls "$WORK/rgb" | wc -l) textures (colour, then transparency)"
  ./realesrgan-ncnn-vulkan -i "$WORK/rgb" -o "$WORK/rgb4" -n "$MODEL" -s 4 -f png
  ./realesrgan-ncnn-vulkan -i "$WORK/a" -o "$WORK/a4" -n "$MODEL" -s 4 -f png
  echo "==> done: $(ls "$WORK/a4" | wc -l) upscaled."
}

merge() {
  [[ -n "$IM" ]] || { echo "ImageMagick not found"; exit 1; }
  mkdir -p "$OUT"
  for f in "$WORK/rgb4"/*.png; do
    n="$(basename "$f")"
    [[ -f "$WORK/a4/$n" ]] || continue
    "$IM" \( "$f" -shave "$((PAD * 4))x$((PAD * 4))" +repage \) \( "$WORK/a4/$n" -shave "$((PAD * 4))x$((PAD * 4))" +repage -colorspace Gray \) \
      -alpha off -compose CopyOpacity -composite "PNG32:$OUT/$n"
  done
  echo "==> $(ls "$OUT" | wc -l) files in textures_hd"
}

case "$STEP" in
  prep) prep ;;
  ai) ai ;;
  merge) merge ;;
  all) prep; ai; merge ;;
  *) echo "usage: $0 [prep|ai|merge]"; exit 1 ;;
esac
