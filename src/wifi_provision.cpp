#include "wifi_provision.h"

#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_wps.h>
#include <esp_event.h>
#include <cstring>

#include "config.h"
#include "secrets.h"
#include "thermostat.h"

extern Thermostat thermo;

#define WPS_TIMEOUT_MS              120000UL  // tempo per premere il tasto sul router
#define WPS_CONNECT_TIMEOUT_MS       25000UL

#define RELAY_SETUP_SSID            "Relay_Setup"
#define RELAY_WAIT_ONLINE_MS         20000UL  // automatico: attesa del rele' gia' configurato
#define RELAY_SCAN_TIMEOUT_MS        15000UL
#define RELAY_AUTO_SCANS                  4   // automatico: il rele' riapre la rete ogni 3 min
#define RELAY_CONNECT_TIMEOUT_MS     15000UL
#define RELAY_RECONNECT_TIMEOUT_MS   30000UL
#define RELAY_ONLINE_TIMEOUT_MS      90000UL

// ===========================================================================
//  Utilita'
// ===========================================================================

// Credenziali della stazione attualmente configurate (anche se non collegata).
static bool read_sta_config(char *ssid, size_t ssid_sz, char *pass, size_t pass_sz) {
    wifi_config_t c;
    if (esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK) return false;
    size_t n = strnlen((const char *)c.sta.ssid, sizeof(c.sta.ssid));
    if (n >= ssid_sz) n = ssid_sz - 1;
    memcpy(ssid, c.sta.ssid, n);
    ssid[n] = '\0';
    n = strnlen((const char *)c.sta.password, sizeof(c.sta.password));
    if (n >= pass_sz) n = pass_sz - 1;
    memcpy(pass, c.sta.password, n);
    pass[n] = '\0';
    return ssid[0] != '\0';
}

static String url_encode(const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    String out;
    for (; *s; ++s) {
        const uint8_t c = (uint8_t)*s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

// ===========================================================================
//  WPS
// ===========================================================================
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_wps_event = 0;   // 1 ok, 2 fallito, 3 timeout, 4 sovrapposizione
static char s_cred_ssid[33];
static char s_cred_pass[65];
static bool s_cred_valid = false;
static bool s_wps_handler = false;

static WpsState s_wps = WpsState::Idle;
static unsigned long s_wps_t0 = 0;
static char s_prev_ssid[33];
static char s_prev_pass[65];
static bool s_prev_valid = false;
static char s_new_ssid[33];
static char s_wps_msg[160] = "";

// Gira nel task degli eventi di sistema: copia i dati e alza un flag.
static void wps_event_handler(void *, esp_event_base_t base, int32_t id, void *data) {
    if (base != WIFI_EVENT) return;
    portENTER_CRITICAL(&s_mux);
    switch (id) {
        case WIFI_EVENT_STA_WPS_ER_SUCCESS: {
            const wifi_event_sta_wps_er_success_t *e = (const wifi_event_sta_wps_er_success_t *)data;
            s_cred_valid = false;
            // Con una sola credenziale l'evento puo' non avere dati: la
            // configurazione e' gia' stata impostata dal modulo WPS.
            if (e && e->ap_cred_cnt > 0) {
                memcpy(s_cred_ssid, e->ap_cred[0].ssid, 32);
                s_cred_ssid[32] = '\0';
                memcpy(s_cred_pass, e->ap_cred[0].passphrase, 64);
                s_cred_pass[64] = '\0';
                s_cred_valid = s_cred_ssid[0] != '\0';
            }
            s_wps_event = 1;
            break;
        }
        case WIFI_EVENT_STA_WPS_ER_FAILED:      s_wps_event = 2; break;
        case WIFI_EVENT_STA_WPS_ER_TIMEOUT:     s_wps_event = 3; break;
        case WIFI_EVENT_STA_WPS_ER_PBC_OVERLAP: s_wps_event = 4; break;
        default: break;
    }
    portEXIT_CRITICAL(&s_mux);
}

static void wps_fail(const char *msg) {
    esp_wifi_wps_disable();
    WiFi.setAutoReconnect(true);
    if (s_prev_valid) {
        // Si torna sulla rete di prima (e la si risalva come rete preferita).
        esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        WiFi.begin(s_prev_ssid, s_prev_pass);
    }
    strlcpy(s_wps_msg, msg, sizeof(s_wps_msg));
    s_wps = WpsState::Failed;
    Serial.printf("WPS: %s\n", msg);
}

void wps_begin() {
    if (s_wps == WpsState::Running || s_wps == WpsState::Connecting || relay_prov_busy()) return;

    if (!s_wps_handler) {
        s_wps_handler = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   &wps_event_handler, nullptr) == ESP_OK;
    }
    s_prev_valid = read_sta_config(s_prev_ssid, sizeof(s_prev_ssid), s_prev_pass, sizeof(s_prev_pass));
    portENTER_CRITICAL(&s_mux);
    s_wps_event = 0;
    s_cred_valid = false;
    portEXIT_CRITICAL(&s_mux);

    // Durante il WPS la riconnessione automatica disturberebbe la procedura.
    WiFi.setAutoReconnect(false);
    if (WiFi.getMode() != WIFI_STA) WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    delay(100);

    esp_wps_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.wps_type = WPS_TYPE_PBC;
    strlcpy(cfg.factory_info.manufacturer, "CronoJ", sizeof(cfg.factory_info.manufacturer));
    strlcpy(cfg.factory_info.model_number, "1", sizeof(cfg.factory_info.model_number));
    strlcpy(cfg.factory_info.model_name, "Cronotermostato", sizeof(cfg.factory_info.model_name));
    strlcpy(cfg.factory_info.device_name, DEVICE_HOSTNAME, sizeof(cfg.factory_info.device_name));

    esp_err_t err = esp_wifi_wps_enable(&cfg);
    if (err == ESP_OK) err = esp_wifi_wps_start(0);
    if (err != ESP_OK) {
        char m[64];
        snprintf(m, sizeof(m), "Avvio WPS non riuscito (errore %d)", (int)err);
        wps_fail(m);
        return;
    }
    s_wps = WpsState::Running;
    s_wps_t0 = millis();
    strlcpy(s_wps_msg, "Premi il tasto WPS sul router", sizeof(s_wps_msg));
    Serial.println("WPS: avviato, in attesa del router");
}

void wps_cancel() {
    if (s_wps == WpsState::Running || s_wps == WpsState::Connecting) wps_fail("Annullato");
}

WpsState wps_tick() {
    if (s_wps == WpsState::Running) {
        int ev;
        portENTER_CRITICAL(&s_mux);
        ev = s_wps_event;
        s_wps_event = 0;
        portEXIT_CRITICAL(&s_mux);

        if (ev == 1) {
            esp_wifi_wps_disable();
            char ssid[33], pass[65];
            bool ok;
            portENTER_CRITICAL(&s_mux);
            ok = s_cred_valid;
            if (ok) {
                memcpy(ssid, s_cred_ssid, sizeof(ssid));
                memcpy(pass, s_cred_pass, sizeof(pass));
            }
            portEXIT_CRITICAL(&s_mux);
            if (!ok) ok = read_sta_config(ssid, sizeof(ssid), pass, sizeof(pass));
            if (!ok) {
                wps_fail("Il router non ha inviato i dati della rete");
                return s_wps;
            }
            strlcpy(s_new_ssid, ssid, sizeof(s_new_ssid));
            // Salvata in memoria permanente: al riavvio il display si ricollega da solo.
            esp_wifi_set_storage(WIFI_STORAGE_FLASH);
            WiFi.setAutoReconnect(true);
            WiFi.begin(ssid, pass);
            memset(pass, 0, sizeof(pass));
            s_wps = WpsState::Connecting;
            s_wps_t0 = millis();
            snprintf(s_wps_msg, sizeof(s_wps_msg), "Router trovato: collegamento a %s...", s_new_ssid);
            Serial.printf("WPS: credenziali ricevute per %s\n", s_new_ssid);
        } else if (ev == 2) {
            wps_fail("Il router ha rifiutato la richiesta WPS");
        } else if (ev == 4) {
            wps_fail("Più router in modalità WPS: riprova tra 2 minuti");
        } else if (ev == 3 || (millis() - s_wps_t0) > WPS_TIMEOUT_MS) {
            wps_fail("Tempo scaduto: nessun router in modalità WPS");
        }
    } else if (s_wps == WpsState::Connecting) {
        if (WiFi.status() == WL_CONNECTED) {
            s_wps = WpsState::Success;
            snprintf(s_wps_msg, sizeof(s_wps_msg), "Collegato a %s", s_new_ssid);
            Serial.printf("WPS: collegato a %s, IP %s\n", s_new_ssid, WiFi.localIP().toString().c_str());
        } else if ((millis() - s_wps_t0) > WPS_CONNECT_TIMEOUT_MS) {
            char m[96];
            snprintf(m, sizeof(m), "Dati ricevuti, ma collegamento a %s non riuscito", s_new_ssid);
            wps_fail(m);
        }
    }
    return s_wps;
}

WpsState wps_state() { return s_wps; }

uint32_t wps_remaining_s() {
    if (s_wps != WpsState::Running) return 0;
    const unsigned long el = millis() - s_wps_t0;
    return el >= WPS_TIMEOUT_MS ? 0 : (uint32_t)((WPS_TIMEOUT_MS - el + 999) / 1000);
}

const char *wps_message() { return s_wps_msg; }

void wps_reset() {
    if (s_wps == WpsState::Success || s_wps == WpsState::Failed) s_wps = WpsState::Idle;
}

// ===========================================================================
//  Configurazione del rele'
// ===========================================================================
static RelayProvState s_rp = RelayProvState::Idle;
static bool s_rp_auto = false;
static unsigned long s_rp_t0 = 0;
static uint8_t s_rp_scans = 0;
static char s_home_ssid[33];
static char s_home_pass[65];
static uint8_t s_ap_bssid[6];
static int32_t s_ap_chan = 0;
static bool s_rp_sent = false;
static char s_rp_msg[200] = "";
static char s_rp_fail_msg[200] = "";

static void rp_set(RelayProvState st, const char *msg) {
    s_rp = st;
    s_rp_t0 = millis();
    if (msg) strlcpy(s_rp_msg, msg, sizeof(s_rp_msg));
}

static void rp_fail(const char *msg) {
    memset(s_home_pass, 0, sizeof(s_home_pass));
    rp_set(RelayProvState::Failed, msg);
    Serial.printf("Config. rele': %s\n", msg);
}

static void rp_done(const char *msg) {
    memset(s_home_pass, 0, sizeof(s_home_pass));
    rp_set(RelayProvState::Done, msg);
    Serial.printf("Config. rele': %s\n", msg);
}

bool relay_prov_available() {
#ifdef RELAY_SETUP_AP_PASSWORD
    return strlen(RELAY_SETUP_AP_PASSWORD) >= 8;
#else
    return false;
#endif
}

static void rp_start_scan() {
    WiFi.scanDelete();
    WiFi.scanNetworks(true /*async*/, false /*nascoste*/, false /*passiva*/, 300);
    s_rp_scans++;
    rp_set(RelayProvState::Scanning, "Ricerca della rete " RELAY_SETUP_SSID "...");
}

// Torna sulla rete di casa; l'esito finale si decide dopo il ricollegamento.
static void rp_reconnect_home(bool sent, const char *fail_msg) {
    s_rp_sent = sent;
    strlcpy(s_rp_fail_msg, fail_msg ? fail_msg : "", sizeof(s_rp_fail_msg));
    WiFi.disconnect(false, false);
    delay(50);
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    WiFi.setAutoReconnect(true);
    WiFi.begin(s_home_ssid, s_home_pass);
    memset(s_home_pass, 0, sizeof(s_home_pass));
    rp_set(RelayProvState::Reconnecting, "Ritorno sulla rete di casa...");
}

void relay_prov_begin(bool automatic) {
    if (relay_prov_busy()) return;
    if (wps_state() == WpsState::Running || wps_state() == WpsState::Connecting) return;
    s_rp_auto = automatic;
    s_rp_scans = 0;
    if (!relay_prov_available()) {
        rp_fail("Manca RELAY_SETUP_AP_PASSWORD in secrets.h");
        return;
    }
    if (WiFi.status() != WL_CONNECTED ||
        !read_sta_config(s_home_ssid, sizeof(s_home_ssid), s_home_pass, sizeof(s_home_pass))) {
        rp_fail("Il display non è collegato alla rete di casa");
        return;
    }
    if (automatic) {
        rp_set(RelayProvState::WaitRelay, "Ricerca del relè sulla rete...");
    } else {
        rp_start_scan();
    }
}

void relay_prov_tick() {
    const unsigned long el = millis() - s_rp_t0;
    char m[200];

    switch (s_rp) {
        case RelayProvState::WaitRelay:
            if (thermo.isRelayOnline()) {
                snprintf(m, sizeof(m), "Relè già collegato (%s)", thermo.getRelayIP().c_str());
                rp_done(m);
            } else if (el > RELAY_WAIT_ONLINE_MS) {
                rp_start_scan();
            }
            break;

        case RelayProvState::Scanning: {
            const int n = WiFi.scanComplete();
            if (n == WIFI_SCAN_RUNNING && el < RELAY_SCAN_TIMEOUT_MS) break;
            int best = -1;
            bool open_found = false;
            for (int i = 0; i < n; i++) {
                if (WiFi.SSID(i) != RELAY_SETUP_SSID) continue;
                // Solo la rete protetta: a una rete aperta con questo nome
                // (firmware vecchio o rete altrui) la password di casa non si invia.
                if (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) { open_found = true; continue; }
                if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
            }
            if (best >= 0) {
                memcpy(s_ap_bssid, WiFi.BSSID(best), 6);
                s_ap_chan = WiFi.channel(best);
            }
            WiFi.scanDelete();

            if (best < 0) {
                if (s_rp_auto && s_rp_scans < RELAY_AUTO_SCANS) {
                    rp_set(RelayProvState::WaitRelay, "Ricerca del relè sulla rete...");
                } else if (open_found) {
                    rp_fail("La rete " RELAY_SETUP_SSID " è senza password: aggiorna il "
                            "firmware del relè (1.3 o successivo).");
                } else if (thermo.isRelayOnline()) {
                    snprintf(m, sizeof(m), "Il relè è già collegato alla rete (%s).",
                             thermo.getRelayIP().c_str());
                    rp_done(m);
                } else {
                    rp_fail("Rete " RELAY_SETUP_SSID " non trovata. Per rimettere il relè in "
                            "configurazione spegnilo e riaccendilo 3 volte (acceso meno di 3 s), "
                            "lascialo acceso e riprova.");
                }
                break;
            }

            // La memoria permanente resta sulla rete di casa.
            esp_wifi_set_storage(WIFI_STORAGE_RAM);
            WiFi.setAutoReconnect(false);
            WiFi.disconnect(false, false);
            delay(50);
#ifdef RELAY_SETUP_AP_PASSWORD
            WiFi.begin(RELAY_SETUP_SSID, RELAY_SETUP_AP_PASSWORD, s_ap_chan, s_ap_bssid);
#endif
            rp_set(RelayProvState::Connecting, "Collegamento al relè...");
            Serial.printf("Config. rele': trovata %s sul canale %d\n", RELAY_SETUP_SSID, (int)s_ap_chan);
            break;
        }

        case RelayProvState::Connecting:
            if (WiFi.status() == WL_CONNECTED) {
                rp_set(RelayProvState::Sending, "Invio dei dati della rete al relè...");
            } else if (el > RELAY_CONNECT_TIMEOUT_MS) {
                rp_reconnect_home(false, "Collegamento alla rete " RELAY_SETUP_SSID " non riuscito "
                                         "(password diversa tra display e relè?)");
            }
            break;

        case RelayProvState::Sending: {
            // Portale WiFiManager del rele': /wifisave?s=<rete>&p=<password>
            HTTPClient http;
            http.setTimeout(6000);
            String url = "http://" + WiFi.gatewayIP().toString() + "/wifisave?s=" +
                         url_encode(s_home_ssid) + "&p=" + url_encode(s_home_pass);
            int code = -1;
            if (http.begin(url)) {
                code = http.GET();
                http.end();
            }
            url = "";
            if (code == HTTP_CODE_OK) {
                Serial.println("Config. rele': dati inviati");
                rp_reconnect_home(true, nullptr);
            } else {
                snprintf(m, sizeof(m), "Il relè non ha accettato i dati (HTTP %d)", code);
                rp_reconnect_home(false, m);
            }
            break;
        }

        case RelayProvState::Reconnecting:
            if (WiFi.status() == WL_CONNECTED || el > RELAY_RECONNECT_TIMEOUT_MS) {
                if (s_rp_sent) {
                    rp_set(RelayProvState::WaitOnline,
                           "Dati inviati: attendo che il relè si colleghi alla rete...");
                } else {
                    rp_fail(s_rp_fail_msg);
                }
            }
            break;

        case RelayProvState::WaitOnline:
            if (thermo.isRelayOnline()) {
                snprintf(m, sizeof(m), "Relè configurato e collegato (%s)", thermo.getRelayIP().c_str());
                rp_done(m);
            } else if (el > RELAY_ONLINE_TIMEOUT_MS) {
                rp_fail("Dati inviati, ma il relè non si è ancora collegato. Controlla che "
                        "sia acceso e vicino al router (il relè usa solo reti a 2,4 GHz).");
            }
            break;

        default:
            break;
    }
}

RelayProvState relay_prov_state() { return s_rp; }

bool relay_prov_busy() {
    return s_rp != RelayProvState::Idle && s_rp != RelayProvState::Done && s_rp != RelayProvState::Failed;
}

bool relay_prov_automatic() { return s_rp_auto; }

const char *relay_prov_message() { return s_rp_msg; }

void relay_prov_reset() {
    if (!relay_prov_busy()) s_rp = RelayProvState::Idle;
}

void relay_prov_request_after_boot() {
    Preferences p;
    if (p.begin("cronoj", false)) {
        p.putBool("relay_prov", true);
        p.end();
    }
}

bool relay_prov_take_boot_request() {
    Preferences p;
    if (!p.begin("cronoj", false)) return false;
    const bool req = p.getBool("relay_prov", false);
    if (req) p.remove("relay_prov");
    p.end();
    return req;
}
