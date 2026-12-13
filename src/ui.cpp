#include <lvgl.h>
#include "ui.h"
#include "network_manager.h" 
#include "config_manager.h"
#include <WiFi.h>
#include <time.h>
#include "config.h" 
#include <LittleFS.h>     
#include <ArduinoJson.h>  
#include <cstring>
#include <cstdio>

#include "thermostat.h"
#include "mqtt_manager.h"
#include "wifi_provision.h"
#include "ui_theme.h"
#include <esp32_smartdisplay.h>
extern Thermostat thermo;

// DICHIARAZIONE IMMAGINI
LV_IMG_DECLARE(logo_splash);
LV_IMG_DECLARE(wx_01);
LV_IMG_DECLARE(wx_02);
LV_IMG_DECLARE(wx_03);
LV_IMG_DECLARE(wx_04);
LV_IMG_DECLARE(wx_09);
LV_IMG_DECLARE(wx_10);
LV_IMG_DECLARE(wx_11);
LV_IMG_DECLARE(wx_13);
LV_IMG_DECLARE(wx_50);

// --- OGGETTI UI ---
lv_obj_t *scr_splash = NULL;
lv_obj_t *lbl_splash_status = NULL;

lv_obj_t *scr_main = NULL;
lv_obj_t *scr_program = NULL;
lv_obj_t *scr_setup = NULL;
lv_obj_t *scr_impegni = NULL;
static lv_obj_t *scr_ota = NULL;
static lv_obj_t *lbl_ota_progress = NULL;
static lv_obj_t *scr_before_ota = NULL;
static uint8_t ota_ui_last_pct = 255;

// Widget Home
lv_obj_t *ui_lbl_hour = NULL;
lv_obj_t *ui_lbl_min = NULL;
lv_obj_t *ui_lbl_dots = NULL;

lv_obj_t *ui_lbl_temp_val = NULL;
lv_obj_t *ui_lbl_hum_val = NULL;
lv_obj_t *ui_lbl_press_val = NULL; 

lv_obj_t *lbl_date = NULL;         
lv_obj_t *lbl_weather_today_val = NULL;
lv_obj_t *lbl_weather_tmrw_val = NULL;
lv_obj_t *img_weather_today = NULL;
lv_obj_t *img_weather_tmrw = NULL;

// Setup
lv_obj_t *lbl_setup_ssid = NULL;
lv_obj_t *lbl_setup_ip = NULL;
lv_obj_t *lbl_setup_gw = NULL;

// Boost
lv_obj_t *btn_boost = NULL;          
lv_obj_t *lbl_boost_status = NULL;   
static int boost_minutes_selection = 30;
static lv_obj_t *lbl_popup_minutes = NULL;

// Programmazione
lv_obj_t *tv_days = NULL;      
lv_obj_t *timelines[7]; 
lv_obj_t *lbl_intervals[7]; 
lv_obj_t *lbl_drag_info[7];
static lv_obj_t * checkboxes[7]; 
static int source_day_for_copy = 0; 
static lv_obj_t *interval_editor_win = NULL;
static lv_obj_t *interval_start_roller = NULL;
static lv_obj_t *interval_end_roller = NULL;
static lv_obj_t *interval_mode_on_btn = NULL;
static lv_obj_t *interval_mode_off_btn = NULL;
static bool interval_mode_set_on = true;
static char interval_time_options[320];
static bool interval_time_options_ready = false;

// Impegni
lv_obj_t *list_impegni = NULL; 

#define TIMELINE_PAD_X 25 
static int prev_drag_slot_idx = -1;   
static int drag_day_idx = -1;
static bool drag_changed = false;

// ============================================================================
//  PROTOTIPI LOCALI (FONDAMENTALI PER EVITARE ERRORI)
// ============================================================================
void load_impegni_to_ui();
void refresh_intervals_display(int ui_idx);
void get_time_string_from_slot(int slot, char* buf);
void create_home_button(lv_obj_t *parent);
void update_main_info_label(bool force);
void create_boost_popup();
void show_relay_error_popup(); // Dichiarata anche in header, ma utile qui
void create_interval_editor_popup(int ui_idx);

// ============================================================================
//  FUNZIONI UTILITY & CALLBACKS
// ============================================================================

static void set_label_text_if_changed(lv_obj_t *label, const char *text) {
    if (!label || !text) return;
    const char *current = lv_label_get_text(label);
    if (current && strcmp(current, text) == 0) return;
    lv_label_set_text(label, text);
}

// ============================================================================
//  STILE COMUNE (palette in ui_theme.h)
// ============================================================================

// Tema scuro di LVGL con font accentato: vale per tutti i widget creati dopo
// (la splash, gia' creata, non cambia).
static void ui_theme_init_once() {
    static bool done = false;
    if (done) return;
    lv_display_t *disp = lv_display_get_default();
    if (!disp) return;
    lv_theme_t *th = lv_theme_default_init(disp, lv_color_hex(UI_COL_ACCENT),
                                           lv_color_hex(UI_COL_HEAT), true, &font_it_14);
    lv_display_set_theme(disp, th);
    done = true;
}

static void ui_style_screen(lv_obj_t *scr) {
    lv_obj_set_style_bg_color(scr, lv_color_hex(UI_COL_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(UI_COL_BG_BOTTOM), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(UI_COL_TEXT), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

// Intestazione standard delle pagine: titolo 24 px + sottotitolo opzionale.
static void ui_page_header(lv_obj_t *scr, const char *title, const char *subtitle) {
    ui_style_screen(scr);
    lv_obj_t *t = lv_label_create(scr);
    lv_obj_set_style_text_font(t, &font_it_24, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_COL_TEXT), 0);
    lv_label_set_text(t, title);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 20, 14);
    if (subtitle) {
        lv_obj_t *s = lv_label_create(scr);
        lv_obj_set_style_text_font(s, &font_it_16, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(UI_COL_TEXT_DIM), 0);
        lv_label_set_text(s, subtitle);
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, 20, 48);
    }
}

static void ui_style_card(lv_obj_t *obj) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(UI_COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(UI_COL_BORDER), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(UI_COL_TEXT), 0);
}

static void ui_style_popup(lv_obj_t *win, uint32_t accent) {
    ui_style_card(win);
    lv_obj_set_style_border_color(win, lv_color_hex(accent), 0);
    lv_obj_set_style_border_width(win, 2, 0);
    lv_obj_set_style_pad_all(win, 16, 0);
}

static void ui_style_button(lv_obj_t *btn, uint32_t color) {
    lv_obj_set_style_bg_color(btn, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_text_color(btn, lv_color_hex(UI_COL_TEXT), 0);
}

static const lv_image_dsc_t* map_weather_icon(const String &iconCode) {
    if (iconCode.length() < 2) return &wx_03;
    const char c0 = iconCode[0];
    const char c1 = iconCode[1];

    if (c0 == '0' && c1 == '1') return &wx_01;
    if (c0 == '0' && c1 == '2') return &wx_02;
    if (c0 == '0' && c1 == '3') return &wx_03;
    if (c0 == '0' && c1 == '4') return &wx_04;
    if (c0 == '0' && c1 == '9') return &wx_09;
    if (c0 == '1' && c1 == '0') return &wx_10;
    if (c0 == '1' && c1 == '1') return &wx_11;
    if (c0 == '1' && c1 == '3') return &wx_13;
    if (c0 == '5' && c1 == '0') return &wx_50;
    return &wx_03;
}

static void nav_event_cb(lv_event_t * e) {
    lv_obj_t * target_screen = (lv_obj_t *)lv_event_get_user_data(e);
    if(target_screen) {
        if(target_screen == scr_impegni) {
            load_impegni_to_ui();
        }
        if(target_screen == scr_program && tv_days) {
            for (int i = 0; i < 7; i++) {
                refresh_intervals_display(i);
                if (timelines[i]) lv_obj_invalidate(timelines[i]);
            }
        }
        lv_screen_load(target_screen);
    }
}

void create_home_button(lv_obj_t *parent) {
    lv_obj_t *btn = lv_button_create(parent);
    // Sempre in alto a destra, nella riga del titolo della pagina
    lv_obj_set_size(btn, 56, 56);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -20, 10);
    ui_style_button(btn, UI_COL_ACCENT);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, LV_SYMBOL_HOME); 
    lv_obj_set_style_text_font(label, &font_it_24, 0);
    lv_obj_center(label);
    lv_obj_add_event_cb(btn, nav_event_cb, LV_EVENT_CLICKED, scr_main);
}

static void error_popup_close_cb(lv_event_t * e) {
    lv_obj_t * win = (lv_obj_t *)lv_event_get_user_data(e);
    lv_obj_delete(win);
}

void show_relay_error_popup() {
    lv_obj_t * win = lv_obj_create(lv_scr_act());
    lv_obj_set_size(win, 450, 300);
    lv_obj_center(win);
    ui_style_popup(win, UI_COL_DANGER);
    lv_obj_remove_flag(win, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_row(win, 12, 0);
    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(win, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * icon = lv_label_create(win);
    lv_label_set_text(icon, LV_SYMBOL_WARNING);
    lv_obj_set_style_text_font(icon, &font_it_36, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(UI_COL_DANGER), 0);

    lv_obj_t * lbl = lv_label_create(win);
    lv_label_set_text(lbl, "Relè non raggiungibile\n\nControlla che sia alimentato\no riavvialo manualmente.");
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(lbl, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_width(lbl, 400);

    lv_obj_t * btn = lv_button_create(win);
    lv_obj_set_size(btn, 160, 50);
    ui_style_button(btn, UI_COL_NEUTRAL);
    lv_obj_add_event_cb(btn, error_popup_close_cb, LV_EVENT_CLICKED, win);

    lv_obj_t * l_btn = lv_label_create(btn);
    lv_label_set_text(l_btn, "CHIUDI");
    lv_obj_set_style_text_font(l_btn, &font_it_20, 0);
    lv_obj_center(l_btn);
}

void get_time_string_from_slot(int slot, char* buf) {
    if(slot > 48) slot = 48;
    int h = slot / 2;
    int m = (slot % 2) * 30;
    sprintf(buf, "%02d:%02d", h, m);
}

// ============================================================================
//  SPLASH SCREEN
// ============================================================================
// Splash con due viste sulla stessa schermata:
//  - avvio: logo + titolo centrati, stato in basso;
//  - configurazione Wi-Fi (Access Point attivo): istruzioni passo-passo valide
//    per qualsiasi telefono, QR come alternativa, stato in basso.
#define SPLASH_CARD_SIZE   200
#define SPLASH_QR_SIZE     184

static lv_obj_t *splash_boot_view = NULL;
static lv_obj_t *splash_wifi_view = NULL;
static lv_obj_t *splash_wps_view = NULL;
static lv_obj_t *lbl_wps_main = NULL;
static lv_obj_t *lbl_wps_btn = NULL;
static bool splash_wps_request = false;   // tocco su "Configura con WPS"
static bool splash_wps_back = false;      // tocco su "Annulla"/"Indietro"
static uint32_t splash_last_countdown = UINT32_MAX;
#define COL_SPLASH_ERR 0xFF5E57

// Escape dei caratteri speciali del formato QR Wi-Fi (\ ; , : ")
static void append_wifi_qr_escaped(String &out, const char *s) {
    for (; *s; ++s) {
        if (*s == '\\' || *s == ';' || *s == ',' || *s == ':' || *s == '"') out += '\\';
        out += *s;
    }
}

static lv_obj_t *create_splash_card(lv_obj_t *parent) {
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, SPLASH_CARD_SIZE, SPLASH_CARD_SIZE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

// Contenitore trasparente a tutto schermo per una vista della splash
static lv_obj_t *create_splash_view(lv_obj_t *parent) {
    lv_obj_t *view = lv_obj_create(parent);
    lv_obj_remove_style_all(view);
    lv_obj_set_size(view, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(view, LV_OBJ_FLAG_SCROLLABLE);
    return view;
}

static lv_obj_t *splash_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color) {
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    return lbl;
}

static void build_splash_boot_view(lv_obj_t *view) {
    // Logo e titolo impilati e centrati nello schermo
    lv_obj_t *col = lv_obj_create(view);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 20, 0);
    lv_obj_align(col, LV_ALIGN_CENTER, 0, -30);

    lv_obj_t *card_logo = create_splash_card(col);
    lv_obj_t *img_logo = lv_image_create(card_logo);
    lv_image_set_src(img_logo, &logo_splash);
    lv_obj_center(img_logo);

    lv_obj_t *lbl_title = splash_label(col, &font_it_24, 0xFFFFFF);
    lv_label_set_text(lbl_title, "Cronotermostato\nSmart V1.0");
    lv_obj_set_style_text_align(lbl_title, LV_TEXT_ALIGN_CENTER, 0);
}

static void build_splash_wifi_view(lv_obj_t *view) {
    const bool has_ap_password = strlen(WIFI_SETUP_AP_PASSWORD) >= 8;

    lv_obj_t *title = splash_label(view, &font_it_24, 0xFFFFFF);
    lv_label_set_text(title, "Configurazione Wi-Fi");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);

    // --- Istruzioni (metodo standard, funziona con qualsiasi telefono) ---
    lv_obj_t *steps = splash_label(view, &font_it_18, 0xFFFFFF);
    lv_obj_set_width(steps, 480);
    lv_label_set_long_mode(steps, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(steps, 6, 0);
    if (has_ap_password) {
        lv_label_set_text_fmt(
            steps,
            "1. Sul telefono apri Impostazioni > Wi-Fi\n"
            "2. Collegati alla rete  %s\n"
            "    password: %s\n"
            "3. Si apre la pagina di configurazione:\n"
            "    scegli la tua rete Wi-Fi e salva\n\n"
            "Se la pagina non si apre da sola,\n"
            "apri il browser su  http://192.168.4.1",
            WIFI_SETUP_AP_SSID, WIFI_SETUP_AP_PASSWORD);
    } else {
        lv_label_set_text_fmt(
            steps,
            "1. Sul telefono apri Impostazioni > Wi-Fi\n"
            "2. Collegati alla rete  %s\n"
            "    (rete aperta, nessuna password)\n"
            "3. Si apre la pagina di configurazione:\n"
            "    scegli la tua rete Wi-Fi e salva\n\n"
            "Se la pagina non si apre da sola,\n"
            "apri il browser su  http://192.168.4.1",
            WIFI_SETUP_AP_SSID);
    }
    lv_obj_align(steps, LV_ALIGN_TOP_LEFT, 40, 90);

    // --- QR come alternativa al passo 2 ---
    lv_obj_t *card_qr = create_splash_card(view);
    lv_obj_align(card_qr, LV_ALIGN_TOP_RIGHT, -50, 84);

    // QR generato dalla configurazione: resta sempre coerente con SSID/password reali.
    String qr_data = "WIFI:S:";
    append_wifi_qr_escaped(qr_data, WIFI_SETUP_AP_SSID);
    if (has_ap_password) {
        qr_data += ";T:WPA;P:";
        append_wifi_qr_escaped(qr_data, WIFI_SETUP_AP_PASSWORD);
        qr_data += ";;";
    } else {
        qr_data += ";T:nopass;;";
    }
    lv_obj_t *qr = lv_qrcode_create(card_qr);
    lv_qrcode_set_size(qr, SPLASH_QR_SIZE);
    lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
    lv_qrcode_set_quiet_zone(qr, true);
    lv_qrcode_update(qr, qr_data.c_str(), qr_data.length());
    lv_obj_center(qr);

    lv_obj_t *qr_hint = splash_label(view, &font_it_14, 0xB0BEC5);
    lv_obj_set_width(qr_hint, 280);
    lv_obj_set_style_text_align(qr_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(qr_hint,
        "Oppure, al passo 2, aggiungi la rete\n"
        "inquadrando questo QR:\n"
        "Android: Wi-Fi > Aggiungi rete > QR\n"
        "iPhone: app Fotocamera");
    lv_obj_align_to(qr_hint, card_qr, LV_ALIGN_OUT_BOTTOM_MID, 0, 14);

    // --- Alternativa senza telefono: tasto WPS del router ---
    lv_obj_t *btn_wps = lv_button_create(view);
    lv_obj_set_size(btn_wps, 320, 56);
    ui_style_button(btn_wps, UI_COL_ACCENT);
    lv_obj_align(btn_wps, LV_ALIGN_TOP_LEFT, 40, 344);
    lv_obj_add_event_cb(btn_wps, [](lv_event_t *) { splash_wps_request = true; },
                        LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_btn = lv_label_create(btn_wps);
    lv_obj_set_style_text_font(lbl_btn, &font_it_20, 0);
    lv_label_set_text(lbl_btn, LV_SYMBOL_WIFI "  Configura con WPS");
    lv_obj_center(lbl_btn);
}

static void build_splash_wps_view(lv_obj_t *view) {
    lv_obj_t *title = splash_label(view, &font_it_24, 0xFFFFFF);
    lv_label_set_text(title, "Configurazione con WPS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);

    lbl_wps_main = splash_label(view, &font_it_24, 0xFFFFFF);
    lv_obj_set_width(lbl_wps_main, 680);
    lv_label_set_long_mode(lbl_wps_main, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(lbl_wps_main, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(lbl_wps_main, 8, 0);
    lv_label_set_text(lbl_wps_main, "");
    lv_obj_align(lbl_wps_main, LV_ALIGN_CENTER, 0, -70);

    lv_obj_t *hint = splash_label(view, &font_it_18, 0xB0BEC5);
    lv_obj_set_width(hint, 680);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(hint,
        "Il tasto WPS di solito è sul retro del router (scritta WPS o due frecce).\n"
        "Ricevuta la rete il termostato si riavvia e configura anche il relè.");
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 40);

    lv_obj_t *btn = lv_button_create(view);
    lv_obj_set_size(btn, 240, 56);
    ui_style_button(btn, UI_COL_NEUTRAL);
    lv_obj_align(btn, LV_ALIGN_CENTER, 0, 130);
    lv_obj_add_event_cb(btn, [](lv_event_t *) { splash_wps_back = true; }, LV_EVENT_CLICKED, NULL);
    lbl_wps_btn = lv_label_create(btn);
    lv_obj_set_style_text_font(lbl_wps_btn, &font_it_20, 0);
    lv_label_set_text(lbl_wps_btn, "Annulla");
    lv_obj_center(lbl_wps_btn);
}

bool ui_splash_take_wps_request() {
    const bool r = splash_wps_request;
    splash_wps_request = false;
    return r;
}

bool ui_splash_take_wps_back() {
    const bool r = splash_wps_back;
    splash_wps_back = false;
    return r;
}

// Vista WPS: istruzioni con tempo rimasto, oppure l'errore con "Indietro".
void ui_splash_show_wps(uint32_t remaining_s, const char *msg, bool failed) {
    if (!scr_splash || !splash_wps_view) return;
    if (lv_screen_active() != scr_splash) lv_screen_load(scr_splash);
    if (lv_obj_has_flag(splash_wps_view, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(splash_boot_view, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(splash_wifi_view, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(splash_wps_view, LV_OBJ_FLAG_HIDDEN);
        set_label_text_if_changed(lbl_splash_status, "");
    }
    char buf[200];
    if (failed) {
        snprintf(buf, sizeof(buf), "%s", msg ? msg : "WPS non riuscito");
    } else if (remaining_s > 0) {
        snprintf(buf, sizeof(buf), "%s\nentro %u:%02u", msg ? msg : "",
                 (unsigned)(remaining_s / 60), (unsigned)(remaining_s % 60));
    } else {
        snprintf(buf, sizeof(buf), "%s", msg ? msg : "");
    }
    set_label_text_if_changed(lbl_wps_main, buf);
    const lv_color_t c = lv_color_hex(failed ? COL_SPLASH_ERR : 0xFFFFFF);
    if (!lv_color_eq(lv_obj_get_style_text_color(lbl_wps_main, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(lbl_wps_main, c, 0);
    }
    set_label_text_if_changed(lbl_wps_btn, failed ? "Indietro" : "Annulla");
}

// Tempo rimasto del portale, in basso nella vista con le istruzioni.
void ui_splash_set_countdown(uint32_t remaining_s) {
    if (!lbl_splash_status || remaining_s == splash_last_countdown) return;
    splash_last_countdown = remaining_s;
    char buf[64];
    snprintf(buf, sizeof(buf), "In attesa di configurazione: %u:%02u",
             (unsigned)(remaining_s / 60), (unsigned)(remaining_s % 60));
    set_label_text_if_changed(lbl_splash_status, buf);
}

void ui_show_splash() {
    if(scr_splash) return;
    scr_splash = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr_splash, lv_color_hex(0x000000), 0);
    lv_obj_remove_flag(scr_splash, LV_OBJ_FLAG_SCROLLABLE);

    splash_boot_view = create_splash_view(scr_splash);
    build_splash_boot_view(splash_boot_view);

    splash_wifi_view = create_splash_view(scr_splash);
    build_splash_wifi_view(splash_wifi_view);
    lv_obj_add_flag(splash_wifi_view, LV_OBJ_FLAG_HIDDEN);

    splash_wps_view = create_splash_view(scr_splash);
    build_splash_wps_view(splash_wps_view);
    lv_obj_add_flag(splash_wps_view, LV_OBJ_FLAG_HIDDEN);

    // --- Stato in basso, centrato ---
    lbl_splash_status = splash_label(scr_splash, &font_it_18, 0xE67E22);
    lv_label_set_text(lbl_splash_status, "Avvio...");
    lv_obj_align(lbl_splash_status, LV_ALIGN_BOTTOM_MID, 0, -24);

    lv_screen_load(scr_splash);
}

// Chiamata quando WiFiManager apre l'Access Point di configurazione.
// Gira nello stesso task di setup() (autoConnect e' bloccante), quindi non ci
// sono accessi concorrenti a LVGL: si aggiorna e si ridisegna subito lo schermo,
// perche' durante il portale lv_timer_handler() non viene chiamato.
void ui_splash_show_wifi_setup(uint32_t timeout_s) {
    if (!scr_splash || !splash_wifi_view) return;
    // ui_init_all() ha gia' reso attiva scr_main: senza questo lv_refr_now()
    // ridisegnerebbe la home (vuota) invece della splash.
    if (lv_screen_active() != scr_splash) lv_screen_load(scr_splash);
    lv_obj_add_flag(splash_boot_view, LV_OBJ_FLAG_HIDDEN);
    if (splash_wps_view) lv_obj_add_flag(splash_wps_view, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(splash_wifi_view, LV_OBJ_FLAG_HIDDEN);
    splash_last_countdown = UINT32_MAX;
    if (lbl_splash_status) {
        lv_label_set_text_fmt(lbl_splash_status,
            "In attesa di configurazione (max %u min)", (unsigned)((timeout_s + 59) / 60));
    }
    lv_refr_now(NULL);
}

void ui_splash_show_status(const char *text) {
    if (!lbl_splash_status || !text) return;
    if (scr_splash && lv_screen_active() != scr_splash) lv_screen_load(scr_splash);
    lv_label_set_text(lbl_splash_status, text);
    lv_refr_now(NULL);
}

// Portale chiuso senza configurazione (timeout): si prosegue senza rete.
void ui_splash_config_mode() {
    if (lbl_splash_status) {
        if (scr_splash && lv_screen_active() != scr_splash) lv_screen_load(scr_splash);
        lv_label_set_text(lbl_splash_status, "Configurazione non completata: avvio senza rete");
        lv_refr_now(NULL);
    }
}

void ui_show_ota_screen(uint8_t progress_pct) {
    if (!scr_ota) {
        scr_ota = lv_obj_create(NULL);
        lv_obj_set_style_bg_color(scr_ota, lv_color_hex(0x050505), 0);
        lv_obj_set_style_bg_grad_color(scr_ota, lv_color_hex(0x001030), 0);
        lv_obj_set_style_bg_grad_dir(scr_ota, LV_GRAD_DIR_VER, 0);

        lv_obj_t *lbl_title = lv_label_create(scr_ota);
        lv_label_set_text(lbl_title, "Aggiornamento OTA");
        lv_obj_set_style_text_font(lbl_title, &font_it_36, 0);
        lv_obj_set_style_text_color(lbl_title, lv_color_hex(0xFFFFFF), 0);
        lv_obj_align(lbl_title, LV_ALIGN_CENTER, 0, -40);

        lbl_ota_progress = lv_label_create(scr_ota);
        lv_label_set_text(lbl_ota_progress, "In corso... 0%");
        lv_obj_set_style_text_font(lbl_ota_progress, &font_it_24, 0);
        lv_obj_set_style_text_color(lbl_ota_progress, lv_color_hex(0xFFD700), 0);
        lv_obj_align(lbl_ota_progress, LV_ALIGN_CENTER, 0, 24);
    }

    if (lbl_ota_progress && progress_pct != ota_ui_last_pct) {
        lv_label_set_text_fmt(lbl_ota_progress, "In corso... %u%%", (unsigned)progress_pct);
        ota_ui_last_pct = progress_pct;
    }

    if (lv_scr_act() != scr_ota) {
        scr_before_ota = lv_scr_act();
        lv_screen_load(scr_ota);
    }
}

void ui_hide_ota_screen() {
    if (!scr_ota || lv_scr_act() != scr_ota) return;
    ota_ui_last_pct = 255;
    if (scr_before_ota) lv_screen_load(scr_before_ota);
    else if (scr_main) lv_screen_load(scr_main);
}

// ============================================================================
//  MAIN SCREEN (Home)
// ============================================================================
static void boost_plus_cb(lv_event_t * e) {
    boost_minutes_selection += 30;
    if(boost_minutes_selection > 480) boost_minutes_selection = 480;
    lv_label_set_text_fmt(lbl_popup_minutes, "%d min", boost_minutes_selection);
}

static void boost_minus_cb(lv_event_t * e) {
    boost_minutes_selection -= 30;
    if(boost_minutes_selection < 30) boost_minutes_selection = 30;
    lv_label_set_text_fmt(lbl_popup_minutes, "%d min", boost_minutes_selection);
}

static void boost_start_cb(lv_event_t * e) {
    lv_obj_t * win = (lv_obj_t *)lv_event_get_user_data(e);
    bool ok = thermo.startBoost(boost_minutes_selection);
    lv_obj_delete(win);
    update_ui(); 
    if (!ok) show_relay_error_popup();
}

static void boost_cancel_cb(lv_event_t * e) {
    lv_obj_t * win = (lv_obj_t *)lv_event_get_user_data(e);
    lv_obj_delete(win);
}

void create_boost_popup() {
    boost_minutes_selection = 30; 
    lv_obj_t * win = lv_obj_create(lv_scr_act());
    const int popup_w = 420;
    const int popup_h = 300;
    const int menu_col_w = 150;
    const int screen_w = lv_obj_get_width(lv_scr_act());
    const int screen_h = lv_obj_get_height(lv_scr_act());
    const int left_area_w = screen_w - menu_col_w;
    int popup_x = (left_area_w - popup_w) / 2;
    if (popup_x < 10) popup_x = 10;
    int popup_y = (screen_h - popup_h) / 2;
    if (popup_y < 10) popup_y = 10;

    lv_obj_set_size(win, popup_w, popup_h);
    lv_obj_set_pos(win, popup_x, popup_y);
    lv_obj_remove_flag(win, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(win, LV_SCROLLBAR_MODE_OFF);
    ui_style_popup(win, UI_COL_HEAT);
    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(win, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(win, 14, 0);
    lv_obj_set_style_pad_all(win, 14, 0);

    lv_obj_t * title = lv_label_create(win);
    lv_label_set_text(title, "Accensione temporizzata");
    lv_obj_set_style_text_font(title, &font_it_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);

    lv_obj_t * cont_sel = lv_obj_create(win);
    lv_obj_set_size(cont_sel, 300, 100);
    lv_obj_remove_flag(cont_sel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(cont_sel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(cont_sel, 0, 0);
    lv_obj_set_style_border_width(cont_sel, 0, 0);
    lv_obj_set_flex_flow(cont_sel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont_sel, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * btn_m = lv_button_create(cont_sel);
    lv_obj_set_size(btn_m, 60, 60);
    ui_style_button(btn_m, UI_COL_SURFACE_HI);
    lv_obj_set_style_radius(btn_m, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_m, boost_minus_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t * lbl_m = lv_label_create(btn_m);
    lv_label_set_text(lbl_m, "-");
    lv_obj_set_style_text_font(lbl_m, &font_it_36, 0);
    lv_obj_center(lbl_m);

    lbl_popup_minutes = lv_label_create(cont_sel);
    lv_obj_set_style_text_font(lbl_popup_minutes, &font_it_36, 0);
    lv_obj_set_style_text_color(lbl_popup_minutes, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(lbl_popup_minutes, "30 min");

    lv_obj_t * btn_p = lv_button_create(cont_sel);
    lv_obj_set_size(btn_p, 60, 60);
    ui_style_button(btn_p, UI_COL_SURFACE_HI);
    lv_obj_set_style_radius(btn_p, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_p, boost_plus_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t * lbl_p = lv_label_create(btn_p);
    lv_label_set_text(lbl_p, "+");
    lv_obj_set_style_text_font(lbl_p, &font_it_36, 0);
    lv_obj_center(lbl_p);

    lv_obj_t * cont_act = lv_obj_create(win);
    lv_obj_set_size(cont_act, 350, 70);
    lv_obj_remove_flag(cont_act, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(cont_act, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(cont_act, 0, 0);
    lv_obj_set_style_border_width(cont_act, 0, 0);
    lv_obj_set_flex_flow(cont_act, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont_act, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * btn_ok = lv_button_create(cont_act);
    lv_obj_set_size(btn_ok, 140, 50);
    ui_style_button(btn_ok, UI_COL_HEAT);
    lv_obj_add_event_cb(btn_ok, boost_start_cb, LV_EVENT_CLICKED, win);
    lv_obj_t * lbl_ok = lv_label_create(btn_ok);
    lv_label_set_text(lbl_ok, "AVVIA");
    lv_obj_set_style_text_font(lbl_ok, &font_it_20, 0);
    lv_obj_center(lbl_ok);

    lv_obj_t * btn_no = lv_button_create(cont_act);
    lv_obj_set_size(btn_no, 140, 50);
    ui_style_button(btn_no, UI_COL_NEUTRAL);
    lv_obj_add_event_cb(btn_no, boost_cancel_cb, LV_EVENT_CLICKED, win);
    lv_obj_t * lbl_no = lv_label_create(btn_no);
    lv_label_set_text(lbl_no, "ANNULLA");
    lv_obj_set_style_text_font(lbl_no, &font_it_20, 0);
    lv_obj_center(lbl_no);
}

static void btn_boost_click_cb(lv_event_t * e) {
    if (!thermo.verifyRelayAvailability(true)) {
        show_relay_error_popup();
        return;
    }
    if(thermo.isHeatingState()) {
        thermo.toggleOverride();
    } else {
        create_boost_popup(); 
    }
}

static lv_obj_t *climate_fixed_label(lv_obj_t *parent, const char *text, int x, int y,
                                     int32_t width, lv_text_align_t align) {
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(lbl, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_obj_set_style_text_align(lbl, align, 0);
    lv_obj_set_width(lbl, width);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, x, y);
    lv_label_set_text(lbl, text);
    return lbl;
}

// --- Barra di stato (in alto a destra nella home) ---
enum { ST_WIFI = 0, ST_MQTT, ST_RELAY, ST_ALARM, ST_COUNT };
static lv_obj_t *status_icons[ST_COUNT] = {NULL};

#define COL_ST_OK    0x7BD88F
#define COL_ST_HEAT  0xFF9F43
#define COL_ST_OFF   0x5D6D7E
#define COL_ST_FAULT 0xFF5E57

static void create_status_bar(lv_obj_t *parent) {
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 32);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    static const char *symbols[ST_COUNT] = {
        LV_SYMBOL_WARNING, LV_SYMBOL_WIFI, LV_SYMBOL_LOOP, LV_SYMBOL_POWER
    };
    // ordine visivo: allarme, wifi, mqtt, rele'
    static const int order[ST_COUNT] = {ST_ALARM, ST_WIFI, ST_MQTT, ST_RELAY};
    for (int k = 0; k < ST_COUNT; k++) {
        lv_obj_t *ic = lv_label_create(bar);
        lv_obj_set_style_text_font(ic, &font_it_20, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(COL_ST_OFF), 0);
        lv_label_set_text(ic, symbols[k]);
        status_icons[order[k]] = ic;
    }
    lv_obj_set_style_text_color(status_icons[ST_ALARM], lv_color_hex(COL_ST_FAULT), 0);
    lv_obj_add_flag(status_icons[ST_ALARM], LV_OBJ_FLAG_HIDDEN);
}

static void set_status_icon(int idx, uint32_t color, bool visible = true) {
    static uint32_t last_color[ST_COUNT] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
    static int last_visible[ST_COUNT] = {-1, -1, -1, -1};
    lv_obj_t *ic = status_icons[idx];
    if (!ic) return;
    if (last_color[idx] != color) {
        lv_obj_set_style_text_color(ic, lv_color_hex(color), 0);
        last_color[idx] = color;
    }
    if (last_visible[idx] != (int)visible) {
        if (visible) lv_obj_remove_flag(ic, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(ic, LV_OBJ_FLAG_HIDDEN);
        last_visible[idx] = (int)visible;
    }
}

static void update_status_bar() {
    const bool wifi = WiFi.status() == WL_CONNECTED;
    set_status_icon(ST_WIFI, wifi ? COL_ST_OK : COL_ST_FAULT);
    set_status_icon(ST_MQTT, (wifi && mqtt_is_connected()) ? COL_ST_OK : COL_ST_OFF);
    uint32_t relay_col = COL_ST_FAULT;
    if (thermo.isRelayOnline()) relay_col = thermo.isHeatingState() ? COL_ST_HEAT : COL_ST_OK;
    set_status_icon(ST_RELAY, relay_col);
    const bool alarm = !thermo.isSensorOk() || thermo.isSafetyLockoutActive();
    set_status_icon(ST_ALARM, COL_ST_FAULT, alarm);
}

// --- Sfondo della home in base al meteo di oggi (gradiente: nessuna immagine) ---
static void apply_weather_background(const String &icon) {
    static String last_icon = "";
    if (!scr_main || icon == last_icon) return;
    last_icon = icon;

    // Toni scuri: testo bianco/giallo sempre leggibile.
    uint32_t top = 0x050505, bottom = 0x001030;          // default (meteo sconosciuto)
    const bool night = icon.length() >= 3 && icon[2] == 'n';
    const String code = icon.substring(0, 2);
    if (night)                                  { top = 0x0A0F2A; bottom = 0x000000; }
    else if (code == "01")                      { top = 0x0E4C9E; bottom = 0x03162E; }  // sereno
    else if (code == "02" || code == "03")      { top = 0x2D4A6B; bottom = 0x0A1420; }  // poco nuvoloso
    else if (code == "04")                      { top = 0x3B4654; bottom = 0x101418; }  // nuvoloso
    else if (code == "09" || code == "10")      { top = 0x1D3247; bottom = 0x05090E; }  // pioggia
    else if (code == "11")                      { top = 0x2E2145; bottom = 0x0A0612; }  // temporale
    else if (code == "13")                      { top = 0x4E6075; bottom = 0x18202A; }  // neve
    else if (code == "50")                      { top = 0x3E464B; bottom = 0x15191B; }  // nebbia

    lv_obj_set_style_bg_color(scr_main, lv_color_hex(top), 0);
    lv_obj_set_style_bg_grad_color(scr_main, lv_color_hex(bottom), 0);
}

// --- Retroilluminazione: abbassata dopo inattivita', primo tocco solo risveglio ---
static lv_obj_t *wake_layer = NULL;
static bool display_dimmed = false;

static void wake_layer_cb(lv_event_t *e) {
    (void)e;
    smartdisplay_lcd_set_backlight(DISPLAY_BRIGHTNESS_ACTIVE);
    display_dimmed = false;
    if (wake_layer) {
        lv_obj_delete_async(wake_layer);
        wake_layer = NULL;
    }
}

static void update_backlight() {
    if (display_dimmed) return;
    if (lv_display_get_inactive_time(NULL) < DISPLAY_DIM_AFTER_MS) return;
    smartdisplay_lcd_set_backlight(DISPLAY_BRIGHTNESS_DIM);
    display_dimmed = true;
    // Livello trasparente sopra tutto: intercetta il tocco di risveglio.
    wake_layer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(wake_layer);
    lv_obj_set_size(wake_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(wake_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(wake_layer, wake_layer_cb, LV_EVENT_PRESSED, NULL);
}

// --- Prossime accensioni: righe "Oggi" / "Domani" con pillole orarie ---
#define HEAT_MAX_PILLS 4
static lv_obj_t *heat_rows[2] = {NULL, NULL};   // contenitori delle pillole

static lv_obj_t *create_heat_row(lv_obj_t *parent, const char *key, int y) {
    lv_obj_t *key_lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(key_lbl, &font_it_18, 0);
    lv_obj_set_style_text_color(key_lbl, lv_color_hex(0xDCEBFF), 0);
    lv_label_set_text(key_lbl, key);
    lv_obj_align(key_lbl, LV_ALIGN_TOP_LEFT, 20, y + 2);

    lv_obj_t *pills = lv_obj_create(parent);
    lv_obj_remove_style_all(pills);
    lv_obj_set_size(pills, 530, 26);
    lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pills, 10, 0);
    lv_obj_remove_flag(pills, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(pills, LV_ALIGN_TOP_LEFT, 100, y);
    return pills;
}

// stile: 0 = futura oggi, 1 = in corso, 2 = domani, 3 = testo semplice (nessuna / +N)
static void add_heat_pill(lv_obj_t *row, const char *text, int style) {
    static const uint32_t bg[]  = {0x1E3A5F, 0xE67E22, 0x22303F, 0x000000};
    static const uint32_t fg[]  = {0xFFFFFF, 0xFFFFFF, 0xB0BEC5, 0x8FA3B8};
    lv_obj_t *pill = lv_label_create(row);
    lv_obj_set_style_text_font(pill, &font_it_18, 0);
    lv_obj_set_style_text_color(pill, lv_color_hex(fg[style]), 0);
    if (style != 3) {
        lv_obj_set_style_bg_color(pill, lv_color_hex(bg[style]), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 12, 0);
        lv_obj_set_style_pad_hor(pill, 10, 0);
        lv_obj_set_style_pad_ver(pill, 2, 0);
    }
    lv_label_set_text(pill, text);
}

void build_scr_main() {
    ui_style_screen(scr_main);   // poi lo sfondo segue il meteo (apply_weather_background)

    // --- COLONNA SINISTRA (DATI) ---
    lv_obj_t *col_left = lv_obj_create(scr_main); 
    lv_obj_set_size(col_left, 650, 480);
    lv_obj_set_style_bg_opa(col_left, 0, 0); 
    lv_obj_set_style_border_width(col_left, 0, 0);
    lv_obj_align(col_left, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_remove_flag(col_left, LV_OBJ_FLAG_SCROLLABLE);

    // RIGA 1: "Domenica 13 Dicembre 20:00" (max ~555 px a 36 px)
    ui_lbl_hour = lv_label_create(col_left);
    lv_obj_set_style_text_font(ui_lbl_hour, &font_it_36, 0);
    lv_obj_set_style_text_color(ui_lbl_hour, lv_color_hex(UI_COL_TEXT), 0);
    lv_obj_set_width(ui_lbl_hour, 620);
    lv_label_set_long_mode(ui_lbl_hour, LV_LABEL_LONG_CLIP);
    lv_obj_align(ui_lbl_hour, LV_ALIGN_TOP_LEFT, 20, 14);
    lv_label_set_text(ui_lbl_hour, "--");

    // RIGA 2: temperatura interna in evidenza (stessa dimensione della data),
    // poi umidita' e pressione. La temperatura ha l'unita' nello stesso testo:
    // a destra c'e' spazio libero, quindi nulla si sposta al cambio di cifre.
    // Umidita' e pressione: numeri in riquadri fissi allineati a destra.
    {
        lv_obj_t *ic = lv_label_create(col_left);
        lv_obj_set_style_text_font(ic, &font_it_24, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(UI_COL_TEXT_DIM), 0);
        lv_label_set_text(ic, LV_SYMBOL_HOME);
        lv_obj_align(ic, LV_ALIGN_TOP_LEFT, 20, 70);

        ui_lbl_temp_val = lv_label_create(col_left);
        lv_obj_set_style_text_font(ui_lbl_temp_val, &font_it_36, 0);
        lv_obj_set_style_text_color(ui_lbl_temp_val, lv_color_hex(0xFFD27A), 0);
        lv_label_set_text(ui_lbl_temp_val, "--.-\xC2\xB0" "C");
        lv_obj_align(ui_lbl_temp_val, LV_ALIGN_TOP_LEFT, 58, 62);

        const int y = 77;   // stessa linea di base del testo a 36 px
        climate_fixed_label(col_left, "Umidità", 230, y, LV_SIZE_CONTENT, LV_TEXT_ALIGN_LEFT);
        ui_lbl_hum_val = climate_fixed_label(col_left, "--", 318, y, 40, LV_TEXT_ALIGN_RIGHT);
        climate_fixed_label(col_left, "%", 362, y, LV_SIZE_CONTENT, LV_TEXT_ALIGN_LEFT);
        climate_fixed_label(col_left, "Pressione", 400, y, LV_SIZE_CONTENT, LV_TEXT_ALIGN_LEFT);
        ui_lbl_press_val = climate_fixed_label(col_left, "----", 504, y, 48, LV_TEXT_ALIGN_RIGHT);
        climate_fixed_label(col_left, "hPa", 556, y, LV_SIZE_CONTENT, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_text_color(ui_lbl_hum_val, lv_color_hex(UI_COL_TEXT), 0);
        lv_obj_set_style_text_color(ui_lbl_press_val, lv_color_hex(UI_COL_TEXT), 0);
    }

    // RIGA 3: Prossime accensioni (oggi e domani), una "pillola" per intervallo
    lbl_date = lv_label_create(col_left);
    lv_obj_set_style_text_font(lbl_date, &font_it_16, 0);
    lv_obj_set_style_text_color(lbl_date, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_obj_set_width(lbl_date, 620);
    lv_label_set_long_mode(lbl_date, LV_LABEL_LONG_CLIP);
    lv_obj_align(lbl_date, LV_ALIGN_TOP_LEFT, 20, 114);
    lv_label_set_text(lbl_date, "Prossime accensioni");
    heat_rows[0] = create_heat_row(col_left, "Oggi", 138);
    heat_rows[1] = create_heat_row(col_left, "Domani", 168);

    // Non usati nel nuovo layout home (mantenuti per compatibilita')
    ui_lbl_min = NULL;
    ui_lbl_dots = NULL;

    // Sezione Meteo
    lv_obj_t *cont_weather_section = lv_obj_create(col_left); 
    lv_obj_set_size(cont_weather_section, 620, 150);
    lv_obj_set_style_bg_opa(cont_weather_section, 0, 0); 
    lv_obj_set_style_border_width(cont_weather_section, 0, 0);
    lv_obj_align(cont_weather_section, LV_ALIGN_TOP_LEFT, 20, 202);
    lv_obj_set_flex_flow(cont_weather_section, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cont_weather_section, 10, 0); 
    lv_obj_remove_flag(cont_weather_section, LV_OBJ_FLAG_SCROLLABLE);

    // Oggi
    lv_obj_t *row_today = lv_obj_create(cont_weather_section);
    lv_obj_set_size(row_today, 620, 54);
    lv_obj_set_style_bg_opa(row_today, 0, 0); 
    lv_obj_set_style_border_width(row_today, 0, 0);
    lv_obj_set_flex_flow(row_today, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row_today, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row_today, 10, 0);
    lv_obj_remove_flag(row_today, LV_OBJ_FLAG_SCROLLABLE);
    
    lv_obj_t *lbl_today = lv_label_create(row_today);
    lv_obj_set_style_text_font(lbl_today, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl_today, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_width(lbl_today, 90);
    lv_label_set_text(lbl_today, "Oggi:");

    img_weather_today = lv_image_create(row_today);
    lv_image_set_src(img_weather_today, &wx_03);
    // Icona di oggi in evidenza: 32 px -> 48 px
    lv_image_set_scale(img_weather_today, 384);
    lv_obj_set_size(img_weather_today, 48, 48);
    lv_image_set_inner_align(img_weather_today, LV_IMAGE_ALIGN_CENTER);

    lbl_weather_today_val = lv_label_create(row_today);
    lv_obj_set_style_text_font(lbl_weather_today_val, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl_weather_today_val, lv_color_hex(UI_COL_TEXT_SOFT), 0);
    lv_obj_set_width(lbl_weather_today_val, 480);
    lv_label_set_long_mode(lbl_weather_today_val, LV_LABEL_LONG_CLIP);
    lv_label_set_text(lbl_weather_today_val, "--°C");

    // Domani
    lv_obj_t *row_tmrw = lv_obj_create(cont_weather_section);
    lv_obj_set_size(row_tmrw, 620, 54);
    lv_obj_set_style_bg_opa(row_tmrw, 0, 0); 
    lv_obj_set_style_border_width(row_tmrw, 0, 0);
    lv_obj_set_flex_flow(row_tmrw, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row_tmrw, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row_tmrw, 10, 0);
    lv_obj_remove_flag(row_tmrw, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl_tmrw = lv_label_create(row_tmrw);
    lv_obj_set_style_text_font(lbl_tmrw, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl_tmrw, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_width(lbl_tmrw, 90); 
    lv_label_set_text(lbl_tmrw, "Domani:");

    img_weather_tmrw = lv_image_create(row_tmrw);
    lv_image_set_src(img_weather_tmrw, &wx_03);

    lbl_weather_tmrw_val = lv_label_create(row_tmrw);
    lv_obj_set_style_text_font(lbl_weather_tmrw_val, &font_it_20, 0);
    lv_obj_set_style_text_color(lbl_weather_tmrw_val, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_obj_set_width(lbl_weather_tmrw_val, 480);
    lv_label_set_long_mode(lbl_weather_tmrw_val, LV_LABEL_LONG_CLIP);
    lv_label_set_text(lbl_weather_tmrw_val, "--°C");

    // Tasto Boost
    lv_obj_t *bot_section = lv_obj_create(col_left); 
    lv_obj_set_size(bot_section, 630, 100); 
    lv_obj_set_style_bg_opa(bot_section, 0, 0); 
    lv_obj_set_style_border_width(bot_section, 0, 0);
    lv_obj_align(bot_section, LV_ALIGN_BOTTOM_LEFT, 10, -10);
    lv_obj_remove_flag(bot_section, LV_OBJ_FLAG_SCROLLABLE);
    
    btn_boost = lv_button_create(bot_section);
    lv_obj_set_size(btn_boost, 340, 76);   // testi su due righe fino a ~300 px
    lv_obj_center(btn_boost);
    lv_obj_add_event_cb(btn_boost, btn_boost_click_cb, LV_EVENT_CLICKED, NULL); 
    lv_obj_set_style_bg_color(btn_boost, lv_color_hex(UI_COL_ACCENT), 0);
    lv_obj_set_style_radius(btn_boost, 14, 0);
    lv_obj_set_style_shadow_width(btn_boost, 0, 0);
    
    lbl_boost_status = lv_label_create(btn_boost);
    lv_obj_set_style_text_font(lbl_boost_status, &font_it_24, 0);
    lv_obj_set_width(lbl_boost_status, 320);
    lv_obj_set_style_text_align(lbl_boost_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lbl_boost_status, LV_LABEL_LONG_WRAP);
    lv_label_set_text(lbl_boost_status, "Brr che freddo!!!"); 
    lv_obj_center(lbl_boost_status);

    // COLONNA DESTRA (MENU)
    lv_obj_t *col_right = lv_obj_create(scr_main); lv_obj_set_size(col_right, 150, 480);
    // Semitrasparente: lascia intravedere lo sfondo meteo
    lv_obj_set_style_bg_color(col_right, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(col_right, LV_OPA_40, 0);
    lv_obj_set_style_border_width(col_right, 0, 0);
    lv_obj_set_style_radius(col_right, 0, 0);
    lv_obj_set_style_pad_hor(col_right, 4, 0);
    lv_obj_set_style_pad_ver(col_right, 16, 0);
    lv_obj_align(col_right, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_remove_flag(col_right, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(col_right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col_right, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // In alto: icone di stato (Wi-Fi, MQTT, rele', allarme)
    create_status_bar(col_right);

    // Pulsanti menu: riquadro scuro uniforme, colore solo sull'icona
    auto create_menu_btn = [&](const char* text, const char* symbol, lv_event_cb_t cb, lv_obj_t* user_data, uint32_t color) {
        lv_obj_t *btn = lv_button_create(col_right);
        lv_obj_set_size(btn, 124, 104);
        ui_style_button(btn, UI_COL_SURFACE);
        lv_obj_set_style_border_color(btn, lv_color_hex(UI_COL_BORDER), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_radius(btn, 14, 0);
        lv_obj_set_style_pad_row(btn, 8, 0);
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *lbl_sym = lv_label_create(btn);
        lv_label_set_text(lbl_sym, symbol);
        lv_obj_set_style_text_font(lbl_sym, &font_it_36, 0);
        lv_obj_set_style_text_color(lbl_sym, lv_color_hex(color), 0);
        lv_obj_t *lbl_txt = lv_label_create(btn);
        lv_label_set_text(lbl_txt, text);
        lv_obj_set_style_text_font(lbl_txt, &font_it_14, 0);
    };

    create_menu_btn("PROGRAMMA", LV_SYMBOL_LIST, nav_event_cb, scr_program, UI_COL_HEAT);
    create_menu_btn("IMPEGNI", LV_SYMBOL_BELL, nav_event_cb, scr_impegni, UI_COL_OK);
    create_menu_btn("SETUP", LV_SYMBOL_SETTINGS, nav_event_cb, scr_setup, UI_COL_TEXT_DIM);
    
    update_main_info_label(true);
}

// ============================================================================
//  ALTRE SCHERMATE (Program, Setup, Impegni)
// ============================================================================

static void impegni_message(const char *text) {
    lv_obj_t *lbl = lv_label_create(list_impegni);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_color(lbl, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_obj_set_style_pad_all(lbl, 12, 0);
}

// "2026-02-19" -> "19 feb 2026"; altri formati restano come sono.
static void format_impegno_date(const char *iso, char *out, size_t out_len) {
    static const char *mesi[] = {"gen", "feb", "mar", "apr", "mag", "giu",
                                 "lug", "ago", "set", "ott", "nov", "dic"};
    int y = 0, m = 0, d = 0;
    if (iso && sscanf(iso, "%4d-%2d-%2d", &y, &m, &d) == 3 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
        snprintf(out, out_len, "%d %s %d", d, mesi[m - 1], y);
    } else {
        snprintf(out, out_len, "%s", iso ? iso : "");
    }
}

// Impegni da /impegni.json. Formati accettati: array di oggetti
// {"id", "date": "AAAA-MM-GG", "text"} oppure array di semplici stringhe.
// Ordinati per data; quelli gia' passati in grigio. Testo a capo, senza scorrimento.
void load_impegni_to_ui() {
    lv_obj_clean(list_impegni);
    if (!LittleFS.exists("/impegni.json")) {
        impegni_message("Nessun impegno salvato.");
        return;
    }
    File file = LittleFS.open("/impegni.json", "r");
    if (!file) {
        impegni_message("Impossibile leggere gli impegni.");
        return;
    }
    DynamicJsonDocument doc(16384);
    DeserializationError error = deserializeJson(doc, file);
    file.close();
    if (error || !doc.is<JsonArray>()) {
        impegni_message("Elenco impegni non valido.");
        return;
    }

    struct Item { const char *date; const char *text; };
    const int MAX_ITEMS = 40;
    static Item items[MAX_ITEMS];
    int count = 0;
    for (JsonVariant v : doc.as<JsonArray>()) {
        if (count >= MAX_ITEMS) break;
        if (v.is<JsonObject>()) {
            items[count].date = v["date"] | "";
            items[count].text = v["text"] | "";
        } else if (v.is<const char *>()) {
            items[count].date = "";
            items[count].text = v.as<const char *>();
        } else {
            continue;
        }
        count++;
    }
    if (count == 0) {
        impegni_message("Nessun impegno salvato.");
        return;
    }

    // Ordine per data crescente (le date ISO si confrontano come stringhe)
    for (int i = 1; i < count; i++) {
        Item k = items[i];
        int j = i - 1;
        while (j >= 0 && strcmp(items[j].date, k.date) > 0) { items[j + 1] = items[j]; j--; }
        items[j + 1] = k;
    }

    char today[11] = "";
    const time_t now = time(NULL);
    struct tm tmv;
    if (now >= 1704067200 && localtime_r(&now, &tmv)) strftime(today, sizeof(today), "%Y-%m-%d", &tmv);

    for (int i = 0; i < count; i++) {
        const bool past = today[0] && items[i].date[0] && strcmp(items[i].date, today) < 0;

        lv_obj_t *row = lv_obj_create(list_impegni);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_ver(row, 10, 0);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_set_style_pad_column(row, 16, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(UI_COL_BORDER), 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        char date_txt[24];
        format_impegno_date(items[i].date, date_txt, sizeof(date_txt));
        lv_obj_t *d = lv_label_create(row);
        lv_obj_set_width(d, 140);
        lv_obj_set_style_text_font(d, &font_it_18, 0);
        lv_obj_set_style_text_color(d, lv_color_hex(past ? UI_COL_TEXT_DIM : UI_COL_HEAT), 0);
        lv_label_set_text(d, date_txt[0] ? date_txt : "-");

        lv_obj_t *t = lv_label_create(row);
        lv_obj_set_flex_grow(t, 1);
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(t, &font_it_20, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(past ? UI_COL_TEXT_DIM : UI_COL_TEXT), 0);
        lv_label_set_text(t, items[i].text);
    }
}

void refresh_intervals_display(int ui_idx) {
    if(ui_idx < 0 || ui_idx >= 7) return;
    if(!lbl_intervals[ui_idx]) return;
    int config_idx = ui_idx;
    uint64_t slots = configManager.data.weekSchedule[config_idx].timeSlots;
    String text = "";
    int count = 0; int i = 0;
    while(i < 48 && count < 3) {
        if ((slots >> i) & 1ULL) {
            int start = i;
            while(i < 48 && ((slots >> i) & 1ULL)) i++;
            int end = i; 
            char bufStart[6], bufEnd[6];
            get_time_string_from_slot(start, bufStart);
            get_time_string_from_slot(end, bufEnd);
            count++;
            text += "Orario " + String(count) + ": " + String(bufStart) + " - " + String(bufEnd) + "\n";
        } else i++;
    }
    if (text == "") text = "Nessuna fascia oraria impostata";
    lv_label_set_text(lbl_intervals[ui_idx], text.c_str());
}

static void timeline_draw_event_cb(lv_event_t * e) {
    lv_obj_t * obj = (lv_obj_t*)lv_event_get_target(e);
    int day_idx = (int)(intptr_t)lv_event_get_user_data(e);
    lv_layer_t * layer = lv_event_get_layer(e);
    lv_area_t obj_coords; lv_obj_get_coords(obj, &obj_coords);
    int w = lv_obj_get_width(obj); int h = lv_obj_get_height(obj);
    int x_start_draw = obj_coords.x1 + TIMELINE_PAD_X;
    int w_draw = w - (2 * TIMELINE_PAD_X);
    int y_start = obj_coords.y1;
    uint64_t slots = configManager.data.weekSchedule[day_idx].timeSlots;
    float slot_w = (float)w_draw / 48.0;
    int bar_h = 57; /* +50% thickness for easier touch interaction */
    int bar_y = y_start + 18;

    lv_draw_rect_dsc_t dsc_bg; lv_draw_rect_dsc_init(&dsc_bg);
    dsc_bg.bg_color = lv_color_hex(0x333333); dsc_bg.bg_opa = LV_OPA_COVER; dsc_bg.radius = 4; 
    lv_area_t bg_area; bg_area.x1 = x_start_draw; bg_area.x2 = x_start_draw + w_draw - 1; bg_area.y1 = bar_y; bg_area.y2 = bar_y + bar_h;
    lv_draw_rect(layer, &dsc_bg, &bg_area);
    
    lv_draw_rect_dsc_t dsc_on; lv_draw_rect_dsc_init(&dsc_on);
    dsc_on.bg_color = lv_color_hex(0x27AE60); dsc_on.bg_opa = LV_OPA_COVER; dsc_on.radius = 4;
    int i = 0;
    while(i < 48) {
        if ((slots >> i) & 1ULL) {
            int start_i = i; while(i < 48 && ((slots >> i) & 1ULL)) i++; int end_i = i; 
            int x1 = x_start_draw + (int)(start_i * slot_w); int x2 = x_start_draw + (int)(end_i * slot_w) - 1;
            lv_area_t on_area; on_area.x1 = x1; on_area.x2 = x2; on_area.y1 = bar_y; on_area.y2 = bar_y + bar_h;
            lv_draw_rect(layer, &dsc_on, &on_area);
        } else i++;
    }

    lv_draw_line_dsc_t dsc_tick;
    lv_draw_line_dsc_init(&dsc_tick);
    dsc_tick.color = lv_color_hex(0xA0A0A0);
    dsc_tick.opa = LV_OPA_70;
    dsc_tick.width = 1;

    lv_draw_label_dsc_t dsc_hour;
    lv_draw_label_dsc_init(&dsc_hour);
    dsc_hour.color = lv_color_hex(0xBEBEBE);
    dsc_hour.font = &font_it_14;
    dsc_hour.align = LV_TEXT_ALIGN_CENTER;

    for (int slot = 0; slot <= 48; slot += 6) { // ogni 3 ore
        int x = x_start_draw + (int)(slot * slot_w);
        if (slot == 48) x = x_start_draw + w_draw;

        dsc_tick.p1.x = x;
        dsc_tick.p1.y = bar_y + bar_h + 2;
        dsc_tick.p2.x = x;
        dsc_tick.p2.y = bar_y + bar_h + 8;
        lv_draw_line(layer, &dsc_tick);

        char hour_txt[4];
        snprintf(hour_txt, sizeof(hour_txt), "%02d", slot / 2);
        dsc_hour.text = hour_txt;
        lv_area_t txt_area;
        txt_area.x1 = x - 12;
        txt_area.x2 = x + 12;
        txt_area.y1 = bar_y + bar_h + 10;
        txt_area.y2 = txt_area.y1 + 14;
        lv_draw_label(layer, &dsc_hour, &txt_area);
    }
}

static int get_timeline_slot_idx(lv_obj_t *obj) {
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return -1;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    int w = lv_obj_get_width(obj);
    int w_draw = w - (2 * TIMELINE_PAD_X);
    if (w_draw <= 0) return -1;

    int rel_x = p.x - coords.x1 - TIMELINE_PAD_X;
    if (rel_x < 0) rel_x = 0;
    if (rel_x >= w_draw) rel_x = w_draw - 1;

    int slot_idx = (rel_x * 48) / w_draw;
    if (slot_idx < 0) slot_idx = 0;
    if (slot_idx > 47) slot_idx = 47;
    return slot_idx;
}

static void toggle_slot(uint64_t *slots, int slot_idx) {
    if (!slots || slot_idx < 0 || slot_idx > 47) return;
    *slots ^= (1ULL << slot_idx);
}

static void invalidate_timeline_bar_range(lv_obj_t *obj, int slot_a, int slot_b) {
    if (!obj) return;
    if (slot_a > slot_b) {
        int t = slot_a;
        slot_a = slot_b;
        slot_b = t;
    }

    if (slot_a < 0) slot_a = 0;
    if (slot_b > 47) slot_b = 47;

    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    int w = lv_obj_get_width(obj);
    int w_draw = w - (2 * TIMELINE_PAD_X);
    if (w_draw <= 0) return;

    float slot_w = (float)w_draw / 48.0f;
    int x_start_draw = coords.x1 + TIMELINE_PAD_X;
    int bar_y = coords.y1 + 18;
    int bar_h = 57;

    lv_area_t inv;
    inv.x1 = x_start_draw + (int)(slot_a * slot_w) - 2;
    inv.x2 = x_start_draw + (int)((slot_b + 1) * slot_w) + 2;
    inv.y1 = bar_y - 2;
    inv.y2 = bar_y + bar_h + 2;

    if (inv.x1 < coords.x1) inv.x1 = coords.x1;
    if (inv.x2 > coords.x2) inv.x2 = coords.x2;
    if (inv.y1 < coords.y1) inv.y1 = coords.y1;
    if (inv.y2 > coords.y2) inv.y2 = coords.y2;

    lv_obj_invalidate_area(obj, &inv);
}

static void timeline_input_event_cb(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) {
        return;
    }

    lv_obj_t *obj = (lv_obj_t *)lv_event_get_target(e);
    int ui_idx = (int)(intptr_t)lv_event_get_user_data(e);
    int config_idx = ui_idx;
    uint64_t *slots = &configManager.data.weekSchedule[config_idx].timeSlots;

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        prev_drag_slot_idx = -1;
        drag_day_idx = -1;
        set_label_text_if_changed(lbl_drag_info[ui_idx], "Trascina per selezionare orari");
        if (drag_changed) {
            refresh_intervals_display(ui_idx);
            configManager.saveConfig();
            update_main_info_label(true);
            drag_changed = false;
        }
        return;
    }

    int current_slot_idx = get_timeline_slot_idx(obj);
    if (current_slot_idx < 0) return;

    if (code == LV_EVENT_PRESSED) {
        prev_drag_slot_idx = current_slot_idx;
        drag_day_idx = config_idx;
        toggle_slot(slots, current_slot_idx);
        drag_changed = true;
        set_label_text_if_changed(lbl_drag_info[ui_idx], "Modifica fascia in corso...");
        invalidate_timeline_bar_range(obj, current_slot_idx - 1, current_slot_idx + 1);
        return;
    }

    if (code == LV_EVENT_PRESSING && drag_day_idx == config_idx && prev_drag_slot_idx != current_slot_idx) {
        int step = (current_slot_idx > prev_drag_slot_idx) ? 1 : -1;
        int first_toggled = -1;
        int last_toggled = -1;
        for (int i = prev_drag_slot_idx + step; ; i += step) {
            toggle_slot(slots, i);
            if (first_toggled < 0) first_toggled = i;
            last_toggled = i;
            if (i == current_slot_idx) break;
        }
        drag_changed = true;
        prev_drag_slot_idx = current_slot_idx;
        if (first_toggled >= 0) {
            invalidate_timeline_bar_range(obj, first_toggled - 1, last_toggled + 1);
        }
    }
}

static void clear_prog_cb(lv_event_t * e) {
    int ui_idx = (int)(intptr_t)lv_event_get_user_data(e);
    int config_idx = ui_idx;
    configManager.data.weekSchedule[config_idx].timeSlots = 0;
    if(timelines[ui_idx]) lv_obj_invalidate(timelines[ui_idx]);
    refresh_intervals_display(ui_idx);
    configManager.saveConfig();
}

static void copy_confirm_cb(lv_event_t * e) {
    lv_obj_t * win = (lv_obj_t *)lv_event_get_user_data(e);
    uint64_t pattern = configManager.data.weekSchedule[source_day_for_copy].timeSlots;
    for(int i=0; i<7; i++) {
        if(lv_obj_has_state(checkboxes[i], LV_STATE_CHECKED)) {
            int config_idx = i;
            configManager.data.weekSchedule[config_idx].timeSlots = pattern;
            if(timelines[i]) lv_obj_invalidate(timelines[i]);
            refresh_intervals_display(i);
        }
    }
    update_main_info_label(true);
    configManager.saveConfig();
    lv_obj_delete(win);
}

static void copy_cancel_cb(lv_event_t * e) { lv_obj_t * win = (lv_obj_t *)lv_event_get_user_data(e); lv_obj_delete(win); }

void create_copy_popup(int uiDayIndex) {
    int configDayIndex = uiDayIndex;
    source_day_for_copy = configDayIndex;
    lv_obj_t * win = lv_obj_create(lv_scr_act()); lv_obj_set_size(win, 500, 350); lv_obj_center(win);
    ui_style_popup(win, UI_COL_ACCENT);
    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    
    lv_obj_t * title = lv_label_create(win); lv_label_set_text(title, "Copia su altri giorni:");
    lv_obj_t * cont_checks = lv_obj_create(win); lv_obj_set_size(cont_checks, 450, 180); lv_obj_set_flex_flow(cont_checks, LV_FLEX_FLOW_ROW_WRAP);
    const char* names[] = {"Lun", "Mar", "Mer", "Gio", "Ven", "Sab", "Dom"};
    for(int i=0; i<7; i++) {
        checkboxes[i] = lv_checkbox_create(cont_checks); lv_checkbox_set_text(checkboxes[i], names[i]);
    }
    lv_obj_t * btn_ok = lv_button_create(win); lv_obj_add_event_cb(btn_ok, copy_confirm_cb, LV_EVENT_CLICKED, win);
    lv_label_set_text(lv_label_create(btn_ok), "CONFERMA");
}

static void open_copy_popup_cb(lv_event_t * e) { int ui_idx = (int)(intptr_t)lv_event_get_user_data(e); create_copy_popup(ui_idx); }

static void build_interval_time_options_once() {
    if (interval_time_options_ready) return;
    size_t used = 0;
    for (int slot = 0; slot <= 48; slot++) {
        int h = slot / 2;
        int m = (slot % 2) * 30;
        int n = snprintf(
            interval_time_options + used,
            sizeof(interval_time_options) - used,
            (slot < 48) ? "%02d:%02d\n" : "%02d:%02d",
            h, m
        );
        if (n <= 0) break;
        used += (size_t)n;
        if (used >= sizeof(interval_time_options)) break;
    }
    interval_time_options[sizeof(interval_time_options) - 1] = '\0';
    interval_time_options_ready = true;
}

static void interval_mode_refresh_btns() {
    if (!interval_mode_on_btn || !interval_mode_off_btn) return;
    lv_obj_set_style_bg_color(interval_mode_on_btn, lv_color_hex(interval_mode_set_on ? UI_COL_OK : UI_COL_NEUTRAL), 0);
    lv_obj_set_style_bg_color(interval_mode_off_btn, lv_color_hex(interval_mode_set_on ? UI_COL_NEUTRAL : UI_COL_DANGER), 0);
}

static void interval_mode_on_cb(lv_event_t * e) {
    (void)e;
    interval_mode_set_on = true;
    interval_mode_refresh_btns();
}

static void interval_mode_off_cb(lv_event_t * e) {
    (void)e;
    interval_mode_set_on = false;
    interval_mode_refresh_btns();
}

static void interval_editor_deleted_cb(lv_event_t * e) {
    (void)e;
    interval_editor_win = NULL;
    interval_start_roller = NULL;
    interval_end_roller = NULL;
    interval_mode_on_btn = NULL;
    interval_mode_off_btn = NULL;
}

static void interval_editor_close_cb(lv_event_t * e) {
    (void)e;
    if (interval_editor_win) lv_obj_delete(interval_editor_win);
}

static void interval_editor_apply_cb(lv_event_t * e) {
    int ui_idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (ui_idx < 0 || ui_idx > 6) return;
    if (!interval_start_roller || !interval_end_roller) return;

    int start_slot = lv_roller_get_selected(interval_start_roller);
    int end_slot = lv_roller_get_selected(interval_end_roller);

    if (start_slot < 0) start_slot = 0;
    if (start_slot > 47) start_slot = 47;
    if (end_slot < 1) end_slot = 1;
    if (end_slot > 48) end_slot = 48;
    if (end_slot <= start_slot) {
        end_slot = start_slot + 1;
        if (end_slot > 48) end_slot = 48;
        lv_roller_set_selected(interval_end_roller, end_slot, LV_ANIM_OFF);
    }

    uint64_t *slots = &configManager.data.weekSchedule[ui_idx].timeSlots;
    for (int i = start_slot; i < end_slot; i++) {
        if (interval_mode_set_on) *slots |= (1ULL << i);
        else *slots &= ~(1ULL << i);
    }

    if (timelines[ui_idx]) {
        invalidate_timeline_bar_range(timelines[ui_idx], start_slot - 1, end_slot + 1);
    }
    refresh_intervals_display(ui_idx);
    configManager.saveConfig();
    update_main_info_label(true);

    set_label_text_if_changed(
        lbl_drag_info[ui_idx],
        interval_mode_set_on ? "Intervallo ON applicato" : "Intervallo OFF applicato"
    );
}

void create_interval_editor_popup(int ui_idx) {
    if (ui_idx < 0 || ui_idx > 6) return;
    if (interval_editor_win) lv_obj_delete(interval_editor_win);

    build_interval_time_options_once();
    interval_mode_set_on = true;

    interval_editor_win = lv_obj_create(lv_scr_act());
    lv_obj_set_size(interval_editor_win, 560, 340);
    lv_obj_center(interval_editor_win);
    lv_obj_remove_flag(interval_editor_win, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(interval_editor_win, LV_SCROLLBAR_MODE_OFF);
    ui_style_popup(interval_editor_win, UI_COL_ACCENT);
    lv_obj_set_style_pad_all(interval_editor_win, 12, 0);
    lv_obj_set_flex_flow(interval_editor_win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(interval_editor_win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(interval_editor_win, interval_editor_deleted_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *title = lv_label_create(interval_editor_win);
    lv_label_set_text(title, "Editor Intervalli");
    lv_obj_set_style_text_font(title, &font_it_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);

    lv_obj_t *hint = lv_label_create(interval_editor_win);
    lv_label_set_text(hint, "Seleziona DA/A e scegli ON o OFF");
    lv_obj_set_style_text_color(hint, lv_color_hex(UI_COL_TEXT_DIM), 0);

    lv_obj_t *row = lv_obj_create(interval_editor_win);
    lv_obj_set_size(row, 520, 190);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(row, 0, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *col_start = lv_obj_create(row);
    lv_obj_set_size(col_start, 160, 180);
    lv_obj_remove_flag(col_start, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(col_start, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(col_start, 0, 0);
    lv_obj_set_style_border_width(col_start, 0, 0);
    lv_obj_set_flex_flow(col_start, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col_start, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_label_set_text(lv_label_create(col_start), "DA");

    interval_start_roller = lv_roller_create(col_start);
    lv_roller_set_options(interval_start_roller, interval_time_options, LV_ROLLER_MODE_NORMAL);
    lv_obj_set_size(interval_start_roller, 130, 130);
    lv_roller_set_visible_row_count(interval_start_roller, 4);

    lv_obj_t *col_end = lv_obj_create(row);
    lv_obj_set_size(col_end, 160, 180);
    lv_obj_remove_flag(col_end, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(col_end, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(col_end, 0, 0);
    lv_obj_set_style_border_width(col_end, 0, 0);
    lv_obj_set_flex_flow(col_end, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col_end, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_label_set_text(lv_label_create(col_end), "A");

    interval_end_roller = lv_roller_create(col_end);
    lv_roller_set_options(interval_end_roller, interval_time_options, LV_ROLLER_MODE_NORMAL);
    lv_obj_set_size(interval_end_roller, 130, 130);
    lv_roller_set_visible_row_count(interval_end_roller, 4);

    lv_obj_t *col_mode = lv_obj_create(row);
    lv_obj_set_size(col_mode, 160, 180);
    lv_obj_remove_flag(col_mode, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(col_mode, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(col_mode, 0, 0);
    lv_obj_set_style_border_width(col_mode, 0, 0);
    lv_obj_set_flex_flow(col_mode, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col_mode, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_label_set_text(lv_label_create(col_mode), "MODALITA'");

    interval_mode_on_btn = lv_button_create(col_mode);
    lv_obj_set_size(interval_mode_on_btn, 110, 45);
    lv_obj_add_event_cb(interval_mode_on_btn, interval_mode_on_cb, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(interval_mode_on_btn), "ON");

    interval_mode_off_btn = lv_button_create(col_mode);
    lv_obj_set_size(interval_mode_off_btn, 110, 45);
    lv_obj_add_event_cb(interval_mode_off_btn, interval_mode_off_cb, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(interval_mode_off_btn), "OFF");
    interval_mode_refresh_btns();

    lv_obj_t *actions = lv_obj_create(interval_editor_win);
    lv_obj_set_size(actions, 520, 58);
    lv_obj_remove_flag(actions, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(actions, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(actions, 0, 0);
    lv_obj_set_style_border_width(actions, 0, 0);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *btn_apply = lv_button_create(actions);
    lv_obj_set_size(btn_apply, 180, 48);
    ui_style_button(btn_apply, UI_COL_ACCENT);
    lv_obj_add_event_cb(btn_apply, interval_editor_apply_cb, LV_EVENT_CLICKED, (void *)(intptr_t)ui_idx);
    lv_label_set_text(lv_label_create(btn_apply), "APPLICA");

    lv_obj_t *btn_close = lv_button_create(actions);
    lv_obj_set_size(btn_close, 180, 48);
    ui_style_button(btn_close, UI_COL_NEUTRAL);
    lv_obj_add_event_cb(btn_close, interval_editor_close_cb, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(btn_close), "CHIUDI");

    uint64_t slots = configManager.data.weekSchedule[ui_idx].timeSlots;
    int first_on = -1;
    int first_off_after = -1;
    for (int i = 0; i < 48; i++) {
        if (((slots >> i) & 1ULL) != 0) {
            if (first_on < 0) first_on = i;
            continue;
        }
        if (first_on >= 0) {
            first_off_after = i;
            break;
        }
    }
    if (first_on < 0) {
        first_on = 12;        // 06:00
        first_off_after = 16; // 08:00
    }
    if (first_off_after < 0) first_off_after = 48;
    lv_roller_set_selected(interval_start_roller, first_on, LV_ANIM_OFF);
    lv_roller_set_selected(interval_end_roller, first_off_after, LV_ANIM_OFF);
}

static void open_interval_editor_cb(lv_event_t * e) {
    int ui_idx = (int)(intptr_t)lv_event_get_user_data(e);
    create_interval_editor_popup(ui_idx);
}

static lv_obj_t *wizard_day_checks[7] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
static constexpr int WIZARD_RANGE_COUNT = 2;
static lv_obj_t *wizard_slot_enable[WIZARD_RANGE_COUNT] = {NULL, NULL};
static lv_obj_t *wizard_slot_start[WIZARD_RANGE_COUNT] = {NULL, NULL};
static lv_obj_t *wizard_slot_end[WIZARD_RANGE_COUNT] = {NULL, NULL};
static lv_obj_t *wizard_status_lbl = NULL;
static int wizard_slot_start_sel[WIZARD_RANGE_COUNT] = {0, 0};
static int wizard_slot_end_sel[WIZARD_RANGE_COUNT] = {0, 0};

static void wizard_roller_event_cb(lv_event_t * e) {
    lv_obj_t *roller = (lv_obj_t *)lv_event_get_target(e);
    const intptr_t packed = (intptr_t)lv_event_get_user_data(e);
    const int idx = (int)(packed >> 1);
    const bool is_end = (packed & 1) != 0;
    if (idx < 0 || idx >= WIZARD_RANGE_COUNT) return;

    int *sel_store = is_end ? &wizard_slot_end_sel[idx] : &wizard_slot_start_sel[idx];
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        *sel_store = lv_roller_get_selected(roller);
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        const int now_sel = lv_roller_get_selected(roller);
        if (now_sel != *sel_store) {
            lv_roller_set_selected(roller, (uint16_t)*sel_store, LV_ANIM_OFF);
        }
    }
}

static void wizard_set_days_mask(uint8_t mask) {
    for (int i = 0; i < 7; i++) {
        if (!wizard_day_checks[i]) continue;
        if (mask & (1U << i)) lv_obj_add_state(wizard_day_checks[i], LV_STATE_CHECKED);
        else lv_obj_remove_state(wizard_day_checks[i], LV_STATE_CHECKED);
    }
}

static uint8_t wizard_get_days_mask() {
    uint8_t mask = 0;
    for (int i = 0; i < 7; i++) {
        if (wizard_day_checks[i] && lv_obj_has_state(wizard_day_checks[i], LV_STATE_CHECKED)) {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}

static void wizard_day_preset_cb(lv_event_t * e) {
    const int preset = (int)(intptr_t)lv_event_get_user_data(e);
    switch (preset) {
        case 0: wizard_set_days_mask(0x7F); break; // Tutti
        case 1: wizard_set_days_mask(0x1F); break; // Lun-Ven
        case 2: wizard_set_days_mask(0x60); break; // Sab-Dom
        default: wizard_set_days_mask(0x00); break; // Nessuno
    }
}

static void wizard_apply_cb(lv_event_t * e) {
    (void)e;
    const uint8_t days_mask = wizard_get_days_mask();
    if (days_mask == 0U) {
        if (wizard_status_lbl) lv_label_set_text(wizard_status_lbl, "Seleziona almeno un giorno.");
        return;
    }

    uint64_t slots_mask = 0;
    int enabled_ranges = 0;
    for (int i = 0; i < WIZARD_RANGE_COUNT; i++) {
        if (!wizard_slot_enable[i] || !wizard_slot_start[i] || !wizard_slot_end[i]) continue;
        if (!lv_obj_has_state(wizard_slot_enable[i], LV_STATE_CHECKED)) continue;

        int start_slot = lv_roller_get_selected(wizard_slot_start[i]);
        int end_slot = lv_roller_get_selected(wizard_slot_end[i]);

        if (start_slot < 0) start_slot = 0;
        if (start_slot > 47) start_slot = 47;
        if (end_slot < 1) end_slot = 1;
        if (end_slot > 48) end_slot = 48;
        if (end_slot <= start_slot) end_slot = start_slot + 1;
        if (end_slot > 48) end_slot = 48;

        for (int s = start_slot; s < end_slot; s++) {
            slots_mask |= (1ULL << s);
        }
        enabled_ranges++;
    }

    if (enabled_ranges == 0) {
        if (wizard_status_lbl) lv_label_set_text(wizard_status_lbl, "Attiva almeno una fascia oraria.");
        return;
    }

    int selected_days = 0;
    for (int day = 0; day < 7; day++) {
        if ((days_mask & (1U << day)) == 0U) continue;
        configManager.data.weekSchedule[day].timeSlots = slots_mask;
        refresh_intervals_display(day);
        selected_days++;
    }

    configManager.saveConfig();
    update_main_info_label(true);

    char status[96];
    snprintf(
        status,
        sizeof(status),
        "Wizard applicato: %d giorni, %d fasce.",
        selected_days,
        enabled_ranges
    );
    if (wizard_status_lbl) lv_label_set_text(wizard_status_lbl, status);
}

static void build_program_wizard_content(lv_obj_t *parent) {
    build_interval_time_options_once();
    lv_obj_set_style_base_dir(parent, LV_BASE_DIR_LTR, 0);
    lv_obj_set_style_pad_all(parent, 0, 0);
    for (int i = 0; i < 7; i++) wizard_day_checks[i] = NULL;
    for (int i = 0; i < WIZARD_RANGE_COUNT; i++) {
        wizard_slot_enable[i] = NULL;
        wizard_slot_start[i] = NULL;
        wizard_slot_end[i] = NULL;
        wizard_slot_start_sel[i] = 0;
        wizard_slot_end_sel[i] = 1;
    }
    wizard_status_lbl = NULL;

    // Vertical tuning knob for the whole wizard content.
    const int content_y_shift = -10;

    lv_obj_t *preset_row = lv_obj_create(parent);
    lv_obj_set_size(preset_row, 730, 40);
    lv_obj_align(preset_row, LV_ALIGN_TOP_LEFT, 14, 12 + content_y_shift);
    lv_obj_remove_flag(preset_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(preset_row, 0, 0);
    lv_obj_set_style_border_width(preset_row, 0, 0);
    lv_obj_set_style_base_dir(preset_row, LV_BASE_DIR_LTR, 0);
    lv_obj_set_flex_flow(preset_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(preset_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const char *preset_labels[4] = {"Tutti", "Lun-Ven", "Sab-Dom", "Nessuno"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *btn = lv_button_create(preset_row);
        lv_obj_set_size(btn, 120, 32);
        ui_style_button(btn, UI_COL_SURFACE_HI);
        lv_obj_set_style_text_font(btn, &font_it_14, 0);
        lv_obj_add_event_cb(btn, wizard_day_preset_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_label_set_text(lv_label_create(btn), preset_labels[i]);
    }

    lv_obj_t *btn_apply = lv_button_create(preset_row);
    lv_obj_set_size(btn_apply, 190, 32);
    ui_style_button(btn_apply, UI_COL_OK);
    lv_obj_set_style_text_font(btn_apply, &font_it_14, 0);
    lv_obj_add_event_cb(btn_apply, wizard_apply_cb, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(btn_apply), "APPLICA AI GIORNI");

    lv_obj_t *days_row = lv_obj_create(parent);
    lv_obj_set_size(days_row, 730, 34);
    lv_obj_align(days_row, LV_ALIGN_TOP_LEFT, 14, 56 + content_y_shift);
    lv_obj_remove_flag(days_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(days_row, 0, 0);
    lv_obj_set_style_border_width(days_row, 0, 0);
    lv_obj_set_style_base_dir(days_row, LV_BASE_DIR_LTR, 0);
    lv_obj_set_flex_flow(days_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(days_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const char *days_short[7] = {"Lun", "Mar", "Mer", "Gio", "Ven", "Sab", "Dom"};
    for (int i = 0; i < 7; i++) {
        lv_obj_t *cb = lv_checkbox_create(days_row);
        lv_checkbox_set_text(cb, days_short[i]);
        lv_obj_set_style_text_font(cb, &font_it_14, 0);
        lv_obj_set_style_text_color(cb, lv_color_hex(UI_COL_TEXT_SOFT), 0);
        wizard_day_checks[i] = cb;
    }
    wizard_set_days_mask(0x1F);

    lv_obj_t *ranges = lv_obj_create(parent);
    lv_obj_set_size(ranges, 730, 286);
    lv_obj_align(ranges, LV_ALIGN_TOP_MID, 0, 90 + content_y_shift);
    lv_obj_remove_flag(ranges, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(ranges, 0, 0);
    lv_obj_set_style_border_width(ranges, 0, 0);
    lv_obj_set_style_pad_all(ranges, 0, 0);
    lv_obj_set_style_pad_column(ranges, 24, 0);
    lv_obj_set_style_base_dir(ranges, LV_BASE_DIR_LTR, 0);
    lv_obj_set_flex_flow(ranges, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ranges, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);

    const int start_defaults[WIZARD_RANGE_COUNT] = {12, 24};
    const int end_defaults[WIZARD_RANGE_COUNT] = {16, 28};
    const int card_w = 330;
    const int card_h = 280;
    const int roller_w = 106;
    const int roller_h = card_h - 12;
    const int roller_gap = 16;
    const int rollers_x = (card_w - (roller_w * 2) - roller_gap) / 2;
    const int roller_y = (card_h - roller_h) / 2;
    for (int i = 0; i < WIZARD_RANGE_COUNT; i++) {
        lv_obj_t *card = lv_obj_create(ranges);
        lv_obj_set_size(card, card_w, card_h);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        ui_style_card(card);
        lv_obj_set_style_bg_color(card, lv_color_hex(UI_COL_SURFACE_HI), 0);
        lv_obj_set_style_pad_all(card, 0, 0);
        lv_obj_set_style_base_dir(card, LV_BASE_DIR_LTR, 0);

        lv_obj_t *r1 = lv_roller_create(card);
        lv_roller_set_options(r1, interval_time_options, LV_ROLLER_MODE_NORMAL);
        lv_obj_set_style_text_font(r1, &font_it_24, 0);
        lv_obj_set_size(r1, roller_w, roller_h);
        lv_roller_set_visible_row_count(r1, 5);
        lv_obj_set_pos(r1, rollers_x, roller_y);
        lv_roller_set_selected(r1, start_defaults[i], LV_ANIM_OFF);
        lv_obj_add_event_cb(r1, wizard_roller_event_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)(i << 1));
        lv_obj_add_event_cb(r1, wizard_roller_event_cb, LV_EVENT_RELEASED, (void *)(intptr_t)(i << 1));
        lv_obj_add_event_cb(r1, wizard_roller_event_cb, LV_EVENT_PRESS_LOST, (void *)(intptr_t)(i << 1));
        wizard_slot_start[i] = r1;
        wizard_slot_start_sel[i] = start_defaults[i];

        lv_obj_t *r2 = lv_roller_create(card);
        lv_roller_set_options(r2, interval_time_options, LV_ROLLER_MODE_NORMAL);
        lv_obj_set_style_text_font(r2, &font_it_24, 0);
        lv_obj_set_size(r2, roller_w, roller_h);
        lv_roller_set_visible_row_count(r2, 5);
        lv_obj_set_pos(r2, rollers_x + roller_w + roller_gap, roller_y);
        lv_roller_set_selected(r2, end_defaults[i], LV_ANIM_OFF);
        lv_obj_add_event_cb(r2, wizard_roller_event_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)((i << 1) | 1));
        lv_obj_add_event_cb(r2, wizard_roller_event_cb, LV_EVENT_RELEASED, (void *)(intptr_t)((i << 1) | 1));
        lv_obj_add_event_cb(r2, wizard_roller_event_cb, LV_EVENT_PRESS_LOST, (void *)(intptr_t)((i << 1) | 1));
        wizard_slot_end[i] = r2;
        wizard_slot_end_sel[i] = end_defaults[i];

        lv_obj_t *lbl_dash = lv_label_create(card);
        lv_label_set_text(lbl_dash, "-");
        lv_obj_set_style_text_font(lbl_dash, &font_it_18, 0);
        lv_obj_align(lbl_dash, LV_ALIGN_CENTER, 0, 0);

        lv_obj_t *cb = lv_checkbox_create(card);
        lv_checkbox_set_text(cb, i == 0 ? "F1" : "F2");
        lv_obj_set_style_text_font(cb, &font_it_20, 0);
        lv_obj_align(cb, LV_ALIGN_BOTTOM_MID, 0, -6);
        lv_obj_add_state(cb, LV_STATE_CHECKED);
        wizard_slot_enable[i] = cb;
    }
}

void build_scr_program() {
    tv_days = NULL;
    for (int i = 0; i < 7; i++) {
        timelines[i] = NULL;
        lbl_intervals[i] = NULL;
        lbl_drag_info[i] = NULL;
    }

    ui_page_header(scr_program, "Programma settimanale",
                   "Scegli i giorni e le fasce di accensione, poi applica");

    lv_obj_t *content = lv_obj_create(scr_program);
    lv_obj_set_size(content, 760, 370);
    lv_obj_align(content, LV_ALIGN_TOP_LEFT, 20, 78);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    ui_style_card(content);
    lv_obj_set_style_bg_opa(content, LV_OPA_60, 0);
    lv_obj_set_style_base_dir(content, LV_BASE_DIR_LTR, 0);
    build_program_wizard_content(content);
    create_home_button(scr_program);
}

void build_scr_impegni() {
    ui_page_header(scr_impegni, "Impegni", "Promemoria salvati sul termostato");
    list_impegni = lv_list_create(scr_impegni);
    lv_obj_set_size(list_impegni, 760, 370);
    lv_obj_align(list_impegni, LV_ALIGN_TOP_LEFT, 20, 78);
    ui_style_card(list_impegni);
    lv_obj_set_style_bg_opa(list_impegni, LV_OPA_60, 0);
    lv_obj_set_style_pad_all(list_impegni, 8, 0);
    lv_obj_set_style_text_font(list_impegni, &font_it_20, 0);
    create_home_button(scr_impegni);
}

static void btn_reset_event_cb(lv_event_t * e) {
    (void)e;
    wifi_reset_settings();
}

// --- Finestra di avanzamento: WPS (1) o configurazione del rele' (2) ---
static lv_obj_t *prov_backdrop = NULL;
static lv_obj_t *prov_msg = NULL;
static lv_obj_t *prov_btn = NULL;
static lv_obj_t *prov_btn_lbl = NULL;
static int prov_kind = 0;
static unsigned long prov_done_ms = 0;
static bool prov_auto_shown = false;

static void prov_popup_close() {
    if (prov_backdrop) lv_obj_delete(prov_backdrop);
    prov_backdrop = NULL;
    prov_msg = NULL;
    prov_btn = NULL;
    prov_btn_lbl = NULL;
    prov_kind = 0;
    prov_done_ms = 0;
}

static void prov_btn_cb(lv_event_t *e) {
    (void)e;
    if (prov_kind == 1 && (wps_state() == WpsState::Running || wps_state() == WpsState::Connecting)) {
        wps_cancel();   // torna alla rete di prima; la finestra mostra l'esito
        return;
    }
    if (prov_kind == 1) wps_reset();
    if (prov_kind == 2) relay_prov_reset();   // se ancora in corso prosegue in background
    prov_popup_close();
}

static void prov_popup_open(int kind, const char *title) {
    prov_popup_close();
    prov_kind = kind;

    // Sfondo che copre lo schermo e blocca i tocchi sotto la finestra
    prov_backdrop = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(prov_backdrop);
    lv_obj_set_size(prov_backdrop, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(prov_backdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(prov_backdrop, LV_OPA_60, 0);
    lv_obj_add_flag(prov_backdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(prov_backdrop, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *win = lv_obj_create(prov_backdrop);
    lv_obj_set_size(win, 560, 300);
    lv_obj_center(win);
    lv_obj_remove_flag(win, LV_OBJ_FLAG_SCROLLABLE);
    ui_style_popup(win, UI_COL_ACCENT);

    lv_obj_t *t = lv_label_create(win);
    lv_obj_set_style_text_font(t, &font_it_24, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_COL_TEXT), 0);
    lv_label_set_text(t, title);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 4);

    prov_msg = lv_label_create(win);
    lv_obj_set_width(prov_msg, 500);
    lv_label_set_long_mode(prov_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(prov_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(prov_msg, &font_it_20, 0);
    lv_obj_set_style_text_color(prov_msg, lv_color_hex(UI_COL_TEXT_SOFT), 0);
    lv_obj_set_style_text_line_space(prov_msg, 6, 0);
    lv_label_set_text(prov_msg, "");
    lv_obj_align(prov_msg, LV_ALIGN_TOP_MID, 0, 56);

    prov_btn = lv_button_create(win);
    lv_obj_set_size(prov_btn, 200, 52);
    ui_style_button(prov_btn, UI_COL_NEUTRAL);
    lv_obj_align(prov_btn, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_add_event_cb(prov_btn, prov_btn_cb, LV_EVENT_CLICKED, NULL);
    prov_btn_lbl = lv_label_create(prov_btn);
    lv_obj_set_style_text_font(prov_btn_lbl, &font_it_20, 0);
    lv_label_set_text(prov_btn_lbl, "Chiudi");
    lv_obj_center(prov_btn_lbl);

    // Con lo schermo attenuato il primo tocco deve solo riaccenderlo
    if (wake_layer) lv_obj_move_foreground(wake_layer);
}

static void btn_wps_setup_cb(lv_event_t *e) {
    (void)e;
    if (relay_prov_busy()) return;
    wps_reset();
    prov_popup_open(1, LV_SYMBOL_WIFI "  Wi-Fi con WPS");
    wps_begin();
}

static void btn_relay_prov_cb(lv_event_t *e) {
    (void)e;
    if (relay_prov_busy() || wps_state() == WpsState::Running || wps_state() == WpsState::Connecting) return;
    relay_prov_reset();
    prov_popup_open(2, LV_SYMBOL_POWER "  Configurazione relè");
    relay_prov_begin(false);
}

static void update_provision_popup() {
    // Configurazione automatica dopo una nuova rete: la finestra compare solo
    // quando serve davvero (rele' non trovato sulla rete, ricerca di Relay_Setup).
    if (!prov_backdrop && !prov_auto_shown && relay_prov_automatic() && relay_prov_busy() &&
        relay_prov_state() != RelayProvState::WaitRelay) {
        prov_auto_shown = true;
        prov_popup_open(2, LV_SYMBOL_POWER "  Configurazione relè");
    }
    if (!prov_backdrop) return;

    char buf[240];
    uint32_t color = UI_COL_TEXT_SOFT;
    const char *btn = "Chiudi";

    if (prov_kind == 1) {
        const WpsState st = wps_state();
        const uint32_t r = wps_remaining_s();
        if (st == WpsState::Running) {
            snprintf(buf, sizeof(buf), "%s\nentro %u:%02u", wps_message(), (unsigned)(r / 60), (unsigned)(r % 60));
            btn = "Annulla";
        } else if (st == WpsState::Connecting) {
            snprintf(buf, sizeof(buf), "%s", wps_message());
            btn = "Annulla";
        } else if (st == WpsState::Success) {
            snprintf(buf, sizeof(buf), "%s\nRiavvio, poi configuro il relè...", wps_message());
            color = COL_ST_OK;
            btn = NULL;
        } else {
            snprintf(buf, sizeof(buf), "%s", wps_message());
            color = (st == WpsState::Failed) ? COL_ST_FAULT : UI_COL_TEXT_SOFT;
        }
    } else {
        const RelayProvState st = relay_prov_state();
        snprintf(buf, sizeof(buf), "%s", relay_prov_message());
        if (st == RelayProvState::Done) {
            color = COL_ST_OK;
            if (!prov_done_ms) prov_done_ms = millis();
            // Esito positivo della procedura automatica: la finestra si chiude da sola
            if (relay_prov_automatic() && millis() - prov_done_ms > 8000) {
                relay_prov_reset();
                prov_popup_close();
                return;
            }
        } else if (st == RelayProvState::Failed) {
            color = COL_ST_FAULT;
        } else if (relay_prov_busy()) {
            btn = "Nascondi";
        }
    }

    set_label_text_if_changed(prov_msg, buf);
    const lv_color_t c = lv_color_hex(color);
    if (!lv_color_eq(lv_obj_get_style_text_color(prov_msg, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(prov_msg, c, 0);
    }
    if (btn) {
        lv_obj_remove_flag(prov_btn, LV_OBJ_FLAG_HIDDEN);
        set_label_text_if_changed(prov_btn_lbl, btn);
    } else {
        lv_obj_add_flag(prov_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void setup_action_button(lv_obj_t *scr, int x, uint32_t color, const char *text, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_set_size(b, 240, 56);
    ui_style_button(b, color);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, x, 304);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &font_it_20, 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
}

// --- Pagina Setup: riquadri Display e Rele' ---
static lv_obj_t *lbl_setup_rssi = NULL;
static lv_obj_t *lbl_relay_state = NULL;
static lv_obj_t *lbl_relay_ip = NULL;
static lv_obj_t *lbl_relay_out = NULL;
static lv_obj_t *lbl_relay_rssi = NULL;

static lv_obj_t *setup_card(lv_obj_t *scr, const char *title, int x) {
    lv_obj_t *card = lv_obj_create(scr);
    lv_obj_set_size(card, 372, 206);
    lv_obj_align(card, LV_ALIGN_TOP_LEFT, x, 78);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    ui_style_card(card);
    lv_obj_set_style_bg_opa(card, LV_OPA_60, 0);
    lv_obj_set_style_pad_all(card, 18, 0);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *t = lv_label_create(card);
    lv_obj_set_style_text_font(t, &font_it_16, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_label_set_text(t, title);
    return card;
}

static lv_obj_t *setup_row(lv_obj_t *card, const char *text) {
    lv_obj_t *l = lv_label_create(card);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(l, &font_it_18, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COL_TEXT), 0);
    lv_label_set_text(l, text);
    return l;
}

void build_scr_setup() {
    ui_page_header(scr_setup, "Impostazioni", "Rete, display e relè");

    lv_obj_t *cd = setup_card(scr_setup, LV_SYMBOL_HOME "  Display", 20);
    lbl_setup_ssid = setup_row(cd, "Rete: --");
    lbl_setup_ip = setup_row(cd, "IP: --");
    lbl_setup_gw = setup_row(cd, "Gateway: --");
    lbl_setup_rssi = setup_row(cd, "Segnale: --");

    lv_obj_t *cr = setup_card(scr_setup, LV_SYMBOL_POWER "  Relè", 408);
    lbl_relay_state = setup_row(cr, "Stato: --");
    lbl_relay_ip = setup_row(cr, "IP: --");
    lbl_relay_out = setup_row(cr, "Uscita: --");
    lbl_relay_rssi = setup_row(cr, "Segnale: --");

    // Azioni di rete: WPS, configurazione del rele', reset (distruttivo, in rosso)
    setup_action_button(scr_setup, 20, UI_COL_ACCENT, LV_SYMBOL_WIFI "  Wi-Fi con WPS", btn_wps_setup_cb);
    setup_action_button(scr_setup, 280, UI_COL_ACCENT, LV_SYMBOL_POWER "  Configura relè", btn_relay_prov_cb);
    setup_action_button(scr_setup, 540, UI_COL_DANGER, LV_SYMBOL_REFRESH "  Reset Wi-Fi", btn_reset_event_cb);

    lv_obj_t *hint = lv_label_create(scr_setup);
    lv_obj_set_style_text_font(hint, &font_it_16, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(UI_COL_TEXT_DIM), 0);
    lv_obj_set_style_text_line_space(hint, 4, 0);
    lv_obj_set_width(hint, 760);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(hint,
        "Wi-Fi con WPS: collega il termostato premendo il tasto WPS del router, poi configura il relè.\n"
        "Configura relè: passa la rete al relè quando è in configurazione (rete Relay_Setup).\n"
        "Reset Wi-Fi: cancella la rete salvata; al riavvio si apre la configurazione.");
    lv_obj_align(hint, LV_ALIGN_TOP_LEFT, 20, 376);

    create_home_button(scr_setup);
}

// Prossime accensioni da programma settimanale: oggi (solo non ancora passate,
// quella in corso evidenziata) e domani. Ricostruisce le pillole solo quando
// cambiano giorno, mezz'ora corrente, programma o modalita'.
static void fill_heat_row(lv_obj_t *row, uint64_t slots, int from_slot, bool is_today,
                          bool skipped = false) {
    lv_obj_clean(row);
    int shown = 0;
    int hidden = 0;
    int i = 0;
    while (i < 48) {
        if (((slots >> i) & 1ULL) == 0ULL) { i++; continue; }
        const int start = i;
        while (i < 48 && ((slots >> i) & 1ULL) != 0ULL) i++;
        const int end = i;                      // esclusivo, 48 = 24:00
        if (is_today && end <= from_slot) continue;   // gia' passata

        if (shown >= HEAT_MAX_PILLS) { hidden++; continue; }
        char s[6], e[6], txt[32];
        get_time_string_from_slot(start, s);
        get_time_string_from_slot(end, e);
        if (is_today && start <= from_slot) {
            if (skipped) {
                snprintf(txt, sizeof(txt), "saltata fino alle %s", e);
                add_heat_pill(row, txt, 3);
            } else {
                snprintf(txt, sizeof(txt), "fino alle %s", e);
                add_heat_pill(row, txt, 1);
            }
        } else {
            snprintf(txt, sizeof(txt), "%s-%s", s, e);
            add_heat_pill(row, txt, is_today ? 0 : 2);
        }
        shown++;
    }
    if (hidden > 0) {
        char more[8];
        snprintf(more, sizeof(more), "+%d", hidden);
        add_heat_pill(row, more, 3);
    }
    if (shown == 0) add_heat_pill(row, "nessuna", 3);
}

void update_main_info_label(bool force) {
    static int last_day_idx = -1;
    static int last_slot = -1;
    static uint64_t last_today = UINT64_MAX;
    static uint64_t last_tmrw = UINT64_MAX;
    static int last_mode = -1;
    static bool last_valid = false;

    if (!lbl_date || !heat_rows[0] || !heat_rows[1]) return;

    const time_t now = time(NULL);
    const bool time_valid = now >= 1704067200;   // 2024-01-01: NTP sincronizzato
    struct tm tmv;
    if (!time_valid || !localtime_r(&now, &tmv)) {
        if (force || last_valid || last_day_idx == -1) {
            set_label_text_if_changed(lbl_date, "Prossime accensioni (ora non ancora sincronizzata)");
            lv_obj_clean(heat_rows[0]);
            lv_obj_clean(heat_rows[1]);
            add_heat_pill(heat_rows[0], "--", 3);
            add_heat_pill(heat_rows[1], "--", 3);
            last_valid = false;
            last_day_idx = -2;
        }
        return;
    }

    const int day_idx = (tmv.tm_wday + 6) % 7;        // 0 = lunedi' (come weekSchedule)
    const int tmrw_idx = (day_idx + 1) % 7;
    const int slot_now = tmv.tm_hour * 2 + (tmv.tm_min >= 30 ? 1 : 0);
    const uint64_t today = configManager.data.weekSchedule[day_idx].timeSlots;
    const uint64_t tmrw = configManager.data.weekSchedule[tmrw_idx].timeSlots;
    const bool skipped = thermo.isScheduleSkipped();
    const int mode = (int)thermo.getControlMode() * 2 + (skipped ? 1 : 0);

    if (!force && last_valid && day_idx == last_day_idx && slot_now == last_slot &&
        today == last_today && tmrw == last_tmrw && mode == last_mode) {
        return;
    }

    if (thermo.getControlMode() == Thermostat::ControlMode::AUTO) {
        set_label_text_if_changed(lbl_date, "Prossime accensioni");
    } else {
        char title[80];
        snprintf(title, sizeof(title), "Prossime accensioni - programma sospeso (modo %s)",
                 thermo.getControlModeName());
        set_label_text_if_changed(lbl_date, title);
    }
    fill_heat_row(heat_rows[0], today, slot_now, true, skipped);
    fill_heat_row(heat_rows[1], tmrw, 0, false);

    last_valid = true;
    last_day_idx = day_idx;
    last_slot = slot_now;
    last_today = today;
    last_tmrw = tmrw;
    last_mode = mode;
}

void ui_init_all() {
    ui_theme_init_once();
    scr_main = lv_obj_create(NULL);
    scr_program = lv_obj_create(NULL);
    scr_setup = lv_obj_create(NULL);
    scr_impegni = lv_obj_create(NULL);

    build_scr_program();
    build_scr_impegni();
    build_scr_setup();
    build_scr_main();

    lv_scr_load(scr_main);
}

void update_current_weather(String temp, String desc, String iconCode) {
    const lv_image_dsc_t *icon = map_weather_icon(iconCode);
    if (img_weather_today && icon) lv_image_set_src(img_weather_today, icon);
    if(lbl_weather_today_val) lv_label_set_text_fmt(lbl_weather_today_val, "%s°C %s", temp.c_str(), desc.c_str());
    apply_weather_background(iconCode);
}

void update_forecast_item(int index, String day, String temp, String desc, String iconCode) {
    (void)day;
    if (index == 1) { 
        const lv_image_dsc_t *icon = map_weather_icon(iconCode);
        if (img_weather_tmrw && icon) lv_image_set_src(img_weather_tmrw, icon);
        if(lbl_weather_tmrw_val) lv_label_set_text_fmt(lbl_weather_tmrw_val, "%s°C %s", temp.c_str(), desc.c_str());
    }
}

// "In fascia": modalita' automatica e mezz'ora corrente attiva nel programma.
// end_slot = fine della fascia in corso (esclusiva, 48 = 24:00).
static bool schedule_comfort_now(int *end_slot) {
    if (thermo.getControlMode() != Thermostat::ControlMode::AUTO) return false;
    const time_t now = time(NULL);
    struct tm tmv;
    if (now < 1704067200 || !localtime_r(&now, &tmv)) return false;
    const int day = (tmv.tm_wday + 6) % 7;
    const int slot = tmv.tm_hour * 2 + (tmv.tm_min >= 30 ? 1 : 0);
    const uint64_t slots = configManager.data.weekSchedule[day].timeSlots;
    if (((slots >> slot) & 1ULL) == 0ULL) return false;
    int end = slot;
    while (end < 48 && ((slots >> end) & 1ULL) != 0ULL) end++;
    if (end_slot) *end_slot = end;
    return true;
}

// Impostato dal server web (altro task); letto solo qui, nel task dell'interfaccia.
static volatile bool impegni_dirty = false;

void ui_impegni_changed() {
    impegni_dirty = true;
}

static void update_setup_page();

void update_ui() {
    update_backlight();
    lv_obj_t *act = lv_scr_act();
    if (impegni_dirty && act == scr_impegni) {
        impegni_dirty = false;
        load_impegni_to_ui();
    }
    if (act == scr_program) {
        static int last_program_tab = -1;
        if (tv_days) {
            const uint32_t idx = lv_tabview_get_tab_active(tv_days);
            if (idx < 7 && (int)idx != last_program_tab) {
                refresh_intervals_display((int)idx);
                if (timelines[idx]) lv_obj_invalidate(timelines[idx]);
                last_program_tab = (int)idx;
            }
        }
        return;
    }

    if (act != scr_main && act != scr_setup) return;

    if (act == scr_main) {
        static char last_daytime[64] = {0};
        static int last_boost_visual_state = -1;
        static char last_boost_text[48] = {0};

        time_t now = time(NULL);
        struct tm timeinfo;
        if (localtime_r(&now, &timeinfo)) {
            if (ui_lbl_hour) {
                const char* days[] = {"Domenica", "Lunedì", "Martedì", "Mercoledì",
                                      "Giovedì", "Venerdì", "Sabato"};
                const char* months[] = {"Gennaio", "Febbraio", "Marzo", "Aprile", "Maggio", "Giugno",
                                        "Luglio", "Agosto", "Settembre", "Ottobre", "Novembre", "Dicembre"};
                int day_idx = (timeinfo.tm_wday >= 0 && timeinfo.tm_wday <= 6) ? timeinfo.tm_wday : 0;
                int month_idx = (timeinfo.tm_mon >= 0 && timeinfo.tm_mon <= 11) ? timeinfo.tm_mon : 0;

                char daytime_buf[64];
                if (now < 1704067200) {   // ora non ancora sincronizzata (NTP)
                    snprintf(daytime_buf, sizeof(daytime_buf), "--");
                } else {
                    snprintf(
                        daytime_buf, sizeof(daytime_buf),
                        "%s %d %s %02d:%02d",
                        days[day_idx], timeinfo.tm_mday, months[month_idx], timeinfo.tm_hour, timeinfo.tm_min
                    );
                }

                if (strcmp(daytime_buf, last_daytime) != 0) {
                    set_label_text_if_changed(ui_lbl_hour, daytime_buf);
                    strncpy(last_daytime, daytime_buf, sizeof(last_daytime) - 1);
                    last_daytime[sizeof(last_daytime) - 1] = '\0';
                }
            }
        }

        update_status_bar();

        const bool sensor_ok = thermo.isSensorOk();
        float t = sensor_ok ? thermo.getCurrentTemp() : NAN;
        float h = sensor_ok ? thermo.getHumidity() : NAN;
        float p = thermo.getPressure();

        {
            char temp_buf[12];
            char hum_buf[12];
            char press_buf[12];

            if (isnan(t)) snprintf(temp_buf, sizeof(temp_buf), "--.-\xC2\xB0" "C");
            else snprintf(temp_buf, sizeof(temp_buf), "%.1f\xC2\xB0" "C", t);

            if (isnan(h)) snprintf(hum_buf, sizeof(hum_buf), "--");
            else snprintf(hum_buf, sizeof(hum_buf), "%.0f", h);

            if (isnan(p) || p <= 0) snprintf(press_buf, sizeof(press_buf), "----");
            else snprintf(press_buf, sizeof(press_buf), "%.0f", p);

            // set_label_text_if_changed ridisegna solo se il testo cambia davvero
            set_label_text_if_changed(ui_lbl_temp_val, temp_buf);
            set_label_text_if_changed(ui_lbl_hum_val, hum_buf);
            set_label_text_if_changed(ui_lbl_press_val, press_buf);
        }

        // Stati del pulsante (il tocco: acceso -> spegne, altrimenti -> boost)
        //  0 non disponibile (grigio)      1 boost (arancione)
        //  2 acceso fuori fascia (rosso)   3 spento fuori fascia (blu)
        //  4 in fascia, sta scaldando (arancione)
        //  5 in fascia, temperatura raggiunta (verde)
        //  6 fascia saltata con "spegni" fino alla sua fine (blu)
        int boost_visual_state = 0;
        char boost_text[48] = {0};
        int comfort_end_slot = -1;
        const bool in_comfort = schedule_comfort_now(&comfort_end_slot);

        if (!sensor_ok) {
            boost_visual_state = 0;
            snprintf(boost_text, sizeof(boost_text), "Errore sensori\nrisc. spento");
        } else if (thermo.isSafetyLockoutActive()) {
            boost_visual_state = 0;
            long rem_min = (thermo.getSafetyLockoutRemainingSeconds() + 59) / 60;
            if (rem_min < 1) rem_min = 1;
            snprintf(boost_text, sizeof(boost_text), "Pausa sicurezza\n-%ld min", rem_min);
        } else if (!thermo.isRelayOnline()) {
            boost_visual_state = 0;
            snprintf(boost_text, sizeof(boost_text), "Verifica\nraggiungibilità relè");
        } else if (thermo.isBoostActive()) {
            boost_visual_state = 1;
            long rem = thermo.getBoostRemainingSeconds();
            long rem_min = (rem + 59) / 60; // arrotondamento per eccesso
            if (rem_min < 1) rem_min = 1;
            snprintf(boost_text, sizeof(boost_text), "Che caldo!!!\n-%ld min", rem_min);
        } else if (thermo.isScheduleSkipped()) {
            // Fascia saltata con "spegni": il tocco apre il boost, che la riattiva
            boost_visual_state = 6;
            const time_t until = thermo.getScheduleSkipUntil();
            struct tm tu;
            if (until && localtime_r(&until, &tu)) {
                snprintf(boost_text, sizeof(boost_text), "Spento\nfino alle %02d:%02d", tu.tm_hour, tu.tm_min);
            } else {
                snprintf(boost_text, sizeof(boost_text), "Spento");
            }
        } else if (in_comfort && thermo.isHeatingState()) {
            boost_visual_state = 4;
            char end_buf[6];
            get_time_string_from_slot(comfort_end_slot, end_buf);
            snprintf(boost_text, sizeof(boost_text), "Riscaldamento acceso\nfino alle %s", end_buf);
        } else if (in_comfort) {
            boost_visual_state = 5;
            snprintf(boost_text, sizeof(boost_text), "Temperatura raggiunta\n%.1f\xC2\xB0", thermo.getTarget());
        } else if (thermo.isHeatingState()) {
            boost_visual_state = 2;
            snprintf(boost_text, sizeof(boost_text), "Acceso\n(Spegni)");
        } else {
            boost_visual_state = 3;
            snprintf(boost_text, sizeof(boost_text), "Brr che freddo!!!");
        }

        if (btn_boost && boost_visual_state != last_boost_visual_state) {
            lv_color_t color = lv_color_hex(UI_COL_ACCENT);
            if (boost_visual_state == 0) color = lv_color_hex(UI_COL_NEUTRAL);
            else if (boost_visual_state == 1 || boost_visual_state == 4) color = lv_color_hex(UI_COL_HEAT);
            else if (boost_visual_state == 2) color = lv_color_hex(UI_COL_DANGER);
            else if (boost_visual_state == 5) color = lv_color_hex(UI_COL_OK);
            lv_obj_set_style_bg_color(btn_boost, color, 0);
            if (boost_visual_state == 0) lv_obj_add_state(btn_boost, LV_STATE_DISABLED);
            else lv_obj_remove_state(btn_boost, LV_STATE_DISABLED);
            last_boost_visual_state = boost_visual_state;
        }

        if (lbl_boost_status && strcmp(boost_text, last_boost_text) != 0) {
            set_label_text_if_changed(lbl_boost_status, boost_text);
            strncpy(last_boost_text, boost_text, sizeof(last_boost_text) - 1);
            last_boost_text[sizeof(last_boost_text) - 1] = '\0';
        }
        
        update_main_info_label(false);
    }
    
    update_provision_popup();

    if (act == scr_setup) {
        update_setup_page();
    }
}

// Qualita' del segnale Wi-Fi da RSSI (dBm), con colore.
static const char *rssi_quality(int rssi, uint32_t *color) {
    if (rssi >= -60) { *color = COL_ST_OK;    return "ottimo"; }
    if (rssi >= -70) { *color = COL_ST_OK;    return "buono"; }
    if (rssi >= -80) { *color = COL_ST_HEAT;  return "sufficiente"; }
    *color = COL_ST_FAULT;
    return "debole";
}

// Cambia colore solo se diverso (evita ridisegni a ogni aggiornamento).
static void set_label_color_if_changed(lv_obj_t *l, uint32_t color) {
    if (!l) return;
    const lv_color_t c = lv_color_hex(color);
    if (!lv_color_eq(lv_obj_get_style_text_color(l, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(l, c, 0);
    }
}

static void update_setup_page() {
    char buf[64];
    uint32_t col = UI_COL_TEXT;

    // --- Display ---
    if (WiFi.status() == WL_CONNECTED) {
        snprintf(buf, sizeof(buf), "Rete: %s", WiFi.SSID().c_str());
        set_label_text_if_changed(lbl_setup_ssid, buf);
        snprintf(buf, sizeof(buf), "IP: %s", WiFi.localIP().toString().c_str());
        set_label_text_if_changed(lbl_setup_ip, buf);
        snprintf(buf, sizeof(buf), "Gateway: %s", WiFi.gatewayIP().toString().c_str());
        set_label_text_if_changed(lbl_setup_gw, buf);
        const int rssi = WiFi.RSSI();
        const char *q = rssi_quality(rssi, &col);
        snprintf(buf, sizeof(buf), "Segnale: %d dBm (%s)", rssi, q);
        set_label_text_if_changed(lbl_setup_rssi, buf);
        set_label_color_if_changed(lbl_setup_rssi, col);
    } else {
        set_label_text_if_changed(lbl_setup_ssid, "Rete: non connesso");
        set_label_text_if_changed(lbl_setup_ip, "IP: --");
        set_label_text_if_changed(lbl_setup_gw, "Gateway: --");
        set_label_text_if_changed(lbl_setup_rssi, "Segnale: --");
        set_label_color_if_changed(lbl_setup_rssi, COL_ST_FAULT);
    }

    // --- Rele' ---
    const bool online = thermo.isRelayOnline();
    const String fw = thermo.getRelayFw();
    if (online) {
        if (fw.length() > 0) snprintf(buf, sizeof(buf), "Stato: online (fw %s)", fw.c_str());
        else snprintf(buf, sizeof(buf), "Stato: online");
        set_label_text_if_changed(lbl_relay_state, buf);
        set_label_color_if_changed(lbl_relay_state, COL_ST_OK);
    } else {
        set_label_text_if_changed(lbl_relay_state, "Stato: non raggiungibile");
        set_label_color_if_changed(lbl_relay_state, COL_ST_FAULT);
    }

    const String ip = thermo.getRelayIP();
    snprintf(buf, sizeof(buf), "IP: %s", (ip.length() == 0 || ip == "0.0.0.0") ? "--" : ip.c_str());
    set_label_text_if_changed(lbl_relay_ip, buf);

    if (online) {
        const bool on = thermo.isHeatingState();
        set_label_text_if_changed(lbl_relay_out, on ? "Uscita: accesa" : "Uscita: spenta");
        set_label_color_if_changed(lbl_relay_out, on ? COL_ST_HEAT : UI_COL_TEXT);
    } else {
        set_label_text_if_changed(lbl_relay_out, "Uscita: --");
        set_label_color_if_changed(lbl_relay_out, UI_COL_TEXT);
    }

    const int relay_rssi = thermo.getRelayRssi();
    if (online && relay_rssi != 0) {
        const char *q = rssi_quality(relay_rssi, &col);
        snprintf(buf, sizeof(buf), "Segnale: %d dBm (%s)", relay_rssi, q);
        set_label_text_if_changed(lbl_relay_rssi, buf);
        set_label_color_if_changed(lbl_relay_rssi, col);
    } else {
        set_label_text_if_changed(lbl_relay_rssi, online ? "Segnale: n/d (firmware vecchio)" : "Segnale: --");
        set_label_color_if_changed(lbl_relay_rssi, UI_COL_TEXT_DIM);
    }
}
