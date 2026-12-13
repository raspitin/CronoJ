# Genera font LVGL 9 (lv_font_fmt_txt, 4 bpp, senza compressione) con le sole
# lettere accentate italiane, da usare con fallback sul Montserrat integrato.
# Uso: python -I gen_accents.py <Montserrat-Medium.ttf> <out.c> [--check]
import sys
from PIL import Image, ImageDraw, ImageFont

SIZES = {14: (16, 3), 16: (18, 3), 18: (21, 4), 20: (22, 4), 24: (27, 5), 36: (40, 7)}
CHARS = [0xC8, 0xE0, 0xE8, 0xE9, 0xEC, 0xF2, 0xF9]   # È à è é ì ò ù


def glyph(font, ch):
    size = font.size
    pad, base = size, size * 2
    img = Image.new("L", (size * 4, size * 3), 0)
    ImageDraw.Draw(img).text((pad, base), ch, font=font, fill=255, anchor="ls")
    adv = round(font.getlength(ch) * 16)
    bbox = img.getbbox()
    if not bbox:
        return dict(w=0, h=0, ofs_x=0, ofs_y=0, adv=adv, nib=[])
    bx0, by0, bx1, by1 = bbox
    crop = img.crop(bbox)
    nib = [min(15, (p + 8) // 17) for p in crop.getdata()]
    return dict(w=bx1 - bx0, h=by1 - by0, ofs_x=bx0 - pad, ofs_y=base - by1, adv=adv, nib=nib)


def check(ttf):
    for size in SIZES:
        f = ImageFont.truetype(ttf, size)
        for ch in "io":
            g = glyph(f, ch)
            print(size, ch, {k: g[k] for k in ("adv", "w", "h", "ofs_x", "ofs_y")})


def generate(ttf, out):
    parts = ['#include <lvgl.h>', '',
             '/* Lettere accentate italiane (Montserrat Medium, 4 bpp) generate da',
             ' * gen_accents.py. Ogni font ricade sul Montserrat integrato della stessa',
             ' * dimensione per tutti gli altri caratteri. */', '']
    unicode_list = ", ".join(str(c - CHARS[0]) for c in CHARS)
    for size, (lh, bl) in SIZES.items():
        f = ImageFont.truetype(ttf, size)
        bitmap, dsc, idx = [], ["    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}"], 0
        for c in CHARS:
            g = glyph(f, chr(c))
            nib = g["nib"] + ([0] if len(g["nib"]) % 2 else [])
            data = [(nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2)]
            dsc.append(f"    {{.bitmap_index = {idx}, .adv_w = {g['adv']}, .box_w = {g['w']}, .box_h = {g['h']}, "
                       f".ofs_x = {g['ofs_x']}, .ofs_y = {g['ofs_y']}}}")
            bitmap += data
            idx += len(data)
        n = f"font_it_{size}"
        rows = [", ".join(f"0x{b:02x}" for b in bitmap[i:i + 16]) for i in range(0, len(bitmap), 16)]
        parts += [
            f"/* ---- {size} px ---- */",
            f"static const uint8_t {n}_bitmap[] = {{", "    " + ",\n    ".join(rows), "};",
            f"static const lv_font_fmt_txt_glyph_dsc_t {n}_glyphs[] = {{", ",\n".join(dsc), "};",
            f"static const uint16_t {n}_unicode[] = {{{unicode_list}}};",
            f"static const lv_font_fmt_txt_cmap_t {n}_cmaps[] = {{",
            f"    {{.range_start = {CHARS[0]}, .range_length = {CHARS[-1] - CHARS[0] + 1}, .glyph_id_start = 1,",
            f"     .unicode_list = {n}_unicode, .glyph_id_ofs_list = NULL, .list_length = {len(CHARS)},",
            "     .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}", "};",
            f"static lv_font_fmt_txt_dsc_t {n}_dsc = {{",
            f"    .glyph_bitmap = {n}_bitmap, .glyph_dsc = {n}_glyphs, .cmaps = {n}_cmaps,",
            "    .kern_dsc = NULL, .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0,",
            "    .bitmap_format = 0,", "};",
            f"const lv_font_t {n} = {{",
            "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
            "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
            f"    .line_height = {lh}, .base_line = {bl},",
            "    .subpx = LV_FONT_SUBPX_NONE, .underline_position = -1, .underline_thickness = 1,",
            f"    .dsc = &{n}_dsc, .fallback = &lv_font_montserrat_{size},",
            "};", ""]
    with open(out, "w", newline="\n", encoding="ascii") as fh:
        fh.write("\n".join(parts))


if __name__ == "__main__":
    if "--check" in sys.argv:
        check(sys.argv[1])
    else:
        generate(sys.argv[1], sys.argv[2])
