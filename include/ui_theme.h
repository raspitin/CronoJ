#ifndef UI_THEME_H
#define UI_THEME_H

#include <lvgl.h>

// Palette comune a tutte le pagine (toni scuri, testo chiaro).
#define UI_COL_BG_TOP      0x0D1B2A   // sfondo pagine: gradiente verticale
#define UI_COL_BG_BOTTOM   0x050A12
#define UI_COL_SURFACE     0x16222F   // riquadri e popup
#define UI_COL_SURFACE_HI  0x22303F   // pulsanti secondari
#define UI_COL_BORDER      0x2E4057
#define UI_COL_TEXT        0xFFFFFF
#define UI_COL_TEXT_SOFT   0xDCEBFF
#define UI_COL_TEXT_DIM    0x8FA3B8
#define UI_COL_ACCENT      0x3498DB   // azioni principali
#define UI_COL_HEAT        0xE67E22   // riscaldamento / programma
#define UI_COL_OK          0x27AE60
#define UI_COL_DANGER      0xC0392B
#define UI_COL_NEUTRAL     0x4A5868   // annulla / disabilitato

// Montserrat con lettere accentate italiane (src/font_it.c): stesse metriche del
// Montserrat integrato, su cui ricadono per tutti gli altri caratteri e simboli.
LV_FONT_DECLARE(font_it_14)
LV_FONT_DECLARE(font_it_16)
LV_FONT_DECLARE(font_it_18)
LV_FONT_DECLARE(font_it_20)
LV_FONT_DECLARE(font_it_24)
LV_FONT_DECLARE(font_it_36)

#endif
