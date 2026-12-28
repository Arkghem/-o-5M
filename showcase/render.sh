#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# o5m_showcase -- one-shot reproduction of every final image in
# showcase/renders/ (2560x1440 PNGs).
#
#   ./showcase/render.sh              render everything
#   O5M_SKIP_BUILD=1 ./showcase/render.sh   reuse the existing build/o5m_showcase
#
# Requirements: a built `o5m_showcase` (the script can build it), a display
# (the app opens a hidden-free GLFW window; on this Mac the 1280x720 logical
# window is a 2560x1440 framebuffer), and one of sips / ImageMagick / Pillow to
# convert the app's PPM captures to PNG. The two composite sheets (Deferred vs
# Forward+ comparison and the G-buffer debug grid) need Python 3 + Pillow.
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="${O5M_SHOWCASE_BIN:-$ROOT/build/o5m_showcase}"
OUT="$ROOT/showcase/renders"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/o5m_showcase.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

if [ "${O5M_SKIP_BUILD:-0}" != "1" ] || [ ! -x "$APP" ]; then
    echo "[render] building o5m_showcase"
    cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build "$ROOT/build" --target o5m_showcase -j >/dev/null
fi

mkdir -p "$OUT" "$TMP"

ppm_to_png() {
    local src="$1" dst="$2"
    if command -v sips >/dev/null 2>&1; then
        sips -s format png "$src" --out "$dst" >/dev/null
    elif command -v magick >/dev/null 2>&1; then
        magick "$src" "$dst"
    elif command -v convert >/dev/null 2>&1; then
        convert "$src" "$dst"
    else
        python3 - "$src" "$dst" <<'PY'
import sys
from PIL import Image
Image.open(sys.argv[1]).save(sys.argv[2])
PY
    fi
}

# run_shot <shot> <output-stem> [extra o5m_showcase args...]
run_shot() {
    local shot="$1" stem="$2"
    shift 2
    echo "[render] $stem  (-shot $shot $*)"
    "$APP" --shot "$shot" --frames 12 --capture-frame 8 \
        --capture "$TMP/$stem.ppm" "$@" >"$TMP/$stem.log" 2>&1
    if grep -qE "Validation Error|\[FAIL\]" "$TMP/$stem.log"; then
        echo "[render] ERROR: validation / app failure for $stem:" >&2
        grep -E "Validation Error|\[FAIL\]" "$TMP/$stem.log" | head -5 >&2
        exit 1
    fi
    ppm_to_png "$TMP/$stem.ppm" "$OUT/$stem.png"
    grep -E "\[perf\]|scene built|final frame draws" "$TMP/$stem.log" | sed 's/^/    /'
}

# --- final product renders -------------------------------------------------
run_shot courtyard_golden  01_courtyard_golden
run_shot courtyard_night   02_courtyard_night
run_shot gallery_hall      03_gallery_hall
run_shot gallery_closeup   04_gallery_closeup
run_shot courtyard_golden  05_forward_plus_courtyard_golden --renderer 2
run_shot courtyard_night   08_debug_tile_lights_courtyard_night --debug tile-lights

# --- debug views of the gallery (Deferred G-buffer channels) ---------------
for view in depth normal albedo material emissive tile-lights; do
    "$APP" --shot gallery_hall --frames 12 --capture-frame 8 --debug "$view" \
        --capture "$TMP/dbg_$view.ppm" >"$TMP/dbg_$view.log" 2>&1
    if grep -qE "Validation Error|\[FAIL\]" "$TMP/dbg_$view.log"; then
        echo "[render] ERROR: validation / app failure for debug view $view" >&2
        exit 1
    fi
    echo "[render] debug view $view"
done

# --- composite sheets ------------------------------------------------------
python3 - "$TMP" "$OUT" <<'PY'
import sys, os
from PIL import Image, ImageDraw, ImageFont

tmp, out = sys.argv[1], sys.argv[2]

def font(size):
    try:
        return ImageFont.load_default(size=size)
    except Exception:
        return ImageFont.load_default()

# 06: side-by-side Deferred vs Forward+ (same shot/camera/lights)
a = Image.open(os.path.join(tmp, "01_courtyard_golden.ppm")).convert("RGB")
b = Image.open(os.path.join(tmp, "05_forward_plus_courtyard_golden.ppm")).convert("RGB")
import numpy as np
da = np.asarray(a, dtype=np.float32)
db = np.asarray(b, dtype=np.float32)
mean_abs = float(np.abs(da - db).mean())
rmse = float(np.sqrt(((da - db) ** 2).mean()))
large = float((np.abs(da - db).max(axis=2) > 2.0).mean() * 100.0)
tw, th, bar = 1280, 720, 64
sheet = Image.new("RGB", (tw * 2, th + bar), (14, 14, 16))
sheet.paste(a.resize((tw, th), Image.LANCZOS), (0, bar))
sheet.paste(b.resize((tw, th), Image.LANCZOS), (tw, bar))
d = ImageDraw.Draw(sheet)
d.text((24, 16), "Deferred  ·  courtyard_golden", fill=(240, 240, 240), font=font(28))
d.text((tw + 24, 16), "Forward+  ·  same shot / camera / lights", fill=(240, 240, 240), font=font(28))
d.text((2 * tw - 590, 22),
       f"mean |diff| {mean_abs:.2f}/255   RMSE {rmse:.2f}   >2-level pixels {large:.2f}%",
       fill=(170, 200, 230), font=font(18))
sheet.save(os.path.join(out, "06_compare_deferred_vs_forward.png"))

# 07: G-buffer / debug contact sheet
views = [("depth", "Depth (linearized)"), ("normal", "G-buffer normal (world, 16F)"),
         ("albedo", "G-buffer albedo (16F)"), ("material", "G-buffer material: R metallic, G roughness, B AO"),
         ("emissive", "G-buffer emissive"), ("tile-lights", "Tile light heatmap (points + area lights / 32)")]
cw, ch, lb = 1280, 720, 48
grid = Image.new("RGB", (cw * 3, (ch + lb) * 2), (10, 10, 12))
gd = ImageDraw.Draw(grid)
f = font(24)
for i, (key, label) in enumerate(views):
    im = Image.open(os.path.join(tmp, f"dbg_{key}.ppm")).convert("RGB").resize((cw, ch), Image.LANCZOS)
    x, y = (i % 3) * cw, (i // 3) * (ch + lb)
    grid.paste(im, (x, y))
    gd.text((x + 14, y + ch + 11), label, fill=(235, 235, 235), font=f)
grid.save(os.path.join(out, "07_debug_gbuffer_grid.png"))
print(f"[render] compare sheet: mean |diff| {mean_abs:.3f}, RMSE {rmse:.3f}, >2 levels {large:.2f}%")
PY

echo "[render] done -> $OUT"
ls -1 "$OUT"
