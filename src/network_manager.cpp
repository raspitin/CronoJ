#include "network_manager.h"
#include "config_manager.h"
#include "config.h"
#include <WiFiManager.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "ui.h"
#include "wifi_provision.h"
#include <cstring>

extern unsigned long last_tick_millis;   // main.cpp: base dei tick LVGL

static bool mdns_started = false;

static void pump_lvgl() {
    const unsigned long now = millis();
    lv_tick_inc(now - last_tick_millis);
    last_tick_millis = now;
    lv_timer_handler();
}

// Portale di configurazione non bloccante: mentre l'Access Point e' attivo lo
// schermo resta interattivo e offre la configurazione con il tasto WPS del router.
// Ritorna true se il display si e' collegato (dal portale).
static bool run_setup_portal(WiFiManager &wm) {
    unsigned long deadline = millis() + (unsigned long)WIFI_SETUP_PORTAL_TIMEOUT_S * 1000UL;
    bool wps_mode = false;

    for (;;) {
        pump_lvgl();

        if (wps_mode) {
            if (ui_splash_take_wps_back()) {
                // Annulla (o Indietro dopo un errore): di nuovo il portale per il telefono.
                wps_cancel();
                wps_reset();
                wps_mode = false;
                if (strlen(WIFI_SETUP_AP_PASSWORD) >= 8) {
                    wm.startConfigPortal(WIFI_SETUP_AP_SSID, WIFI_SETUP_AP_PASSWORD);
                } else {
                    wm.startConfigPortal(WIFI_SETUP_AP_SSID);
                }
                deadline = millis() + (unsigned long)WIFI_SETUP_PORTAL_TIMEOUT_S * 1000UL;
                continue;
            }
            const WpsState st = wps_tick();
            ui_splash_show_wps(wps_remaining_s(), wps_message(), st == WpsState::Failed);
            if (st == WpsState::Success) {
                // Il rele' si configura al prossimo avvio, sulla rete appena ricevuta.
                relay_prov_request_after_boot();
                char msg[96];
                snprintf(msg, sizeof(msg), "%s: riavvio...", wps_message());
                ui_splash_show_status(msg);
                for (int i = 0; i < 40; i++) { pump_lvgl(); delay(50); }
                ESP.restart();
            }
            delay(5);
            continue;
        }

        if (ui_splash_take_wps_request()) {
            wm.stopConfigPortal();
            wps_begin();
            wps_mode = true;
            continue;
        }

        if (wm.process()) return true;   // salvato e collegato dal portale

        const long left_ms = (long)(deadline - millis());
        if (!wm.getConfigPortalActive() || left_ms <= 0) {
            wm.stopConfigPortal();
            return false;
        }
        ui_splash_set_countdown((uint32_t)(left_ms / 1000));
        delay(5);
    }
}

bool shouldSaveConfig = false;

void saveConfigCallback() {
    Serial.println("Configurazione modificata nel portale -> Salvataggio richiesto.");
    shouldSaveConfig = true;
}

// Funzione helper per rimuovere spazi iniziali e finali
String trimString(const char* str) {
    String s = String(str);
    s.trim();
    return s;
}

bool network_start_mdns() {
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }
    if (mdns_started) {
        return true;
    }
    if (!MDNS.begin(DEVICE_HOSTNAME)) {
        Serial.println("mDNS start failed");
        return false;
    }
    MDNS.addService("http", "tcp", 80);
    mdns_started = true;
    Serial.printf("mDNS attivo: http://%s.local\n", DEVICE_HOSTNAME);
    return true;
}

void network_stop_mdns() {
    if (!mdns_started) return;
    MDNS.end();
    mdns_started = false;
}

bool setup_network() {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(DEVICE_HOSTNAME);

    WiFiManager wm;
    wm.setHostname(DEVICE_HOSTNAME);

    // Parametri Custom
    WiFiManagerParameter custom_wkey("wkey", "OpenWeather API Key", configManager.data.weatherKey, 64);
    WiFiManagerParameter custom_city("city", "Citta (es. Rome)", configManager.data.weatherCity, 32);
    WiFiManagerParameter custom_country("country", "Paese (es. IT)", configManager.data.weatherCountry, 4);
    WiFiManagerParameter custom_tz("tz", "Timezone", configManager.data.timezone, 64);

    wm.addParameter(&custom_wkey);
    wm.addParameter(&custom_city);
    wm.addParameter(&custom_country);
    wm.addParameter(&custom_tz);

    // CALLBACK: Se non trova WiFi e apre l'AP, mostra le istruzioni di configurazione.
    // WiFiManager la chiama in modo sincrono dentro autoConnect(), nello stesso task
    // di setup(): nessun altro task usa LVGL in questa fase (il task meteo parte dopo).
    wm.setAPCallback([](WiFiManager *myWiFiManager) {
        (void)myWiFiManager;
        Serial.println("Modalità Configurazione AP Attiva");
        ui_splash_show_wifi_setup(WIFI_SETUP_PORTAL_TIMEOUT_S);
    });

    wm.setSaveConfigCallback(saveConfigCallback);
    wm.setDebugOutput(true);
    wm.setConfigPortalTimeout(WIFI_SETUP_PORTAL_TIMEOUT_S);

    // Avvio connessione automatica. Portale non bloccante: se non c'e' una rete
    // valida autoConnect() apre l'Access Point e ritorna subito; il portale
    // viene poi servito da run_setup_portal() insieme allo schermo (pulsante WPS).
    wm.setConfigPortalBlocking(false);
    bool res = false;
    if (strlen(WIFI_SETUP_AP_PASSWORD) >= 8) {
        res = wm.autoConnect(WIFI_SETUP_AP_SSID, WIFI_SETUP_AP_PASSWORD);
    } else {
        res = wm.autoConnect(WIFI_SETUP_AP_SSID);
    }
    if (!res && wm.getConfigPortalActive()) {
        res = run_setup_portal(wm);
    }

    if (!res) {
        Serial.println("Connessione fallita o timeout scaduto.");
        return false;
    }

    Serial.println("WiFi Connesso!");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
    Serial.printf("Hostname: %s\n", DEVICE_HOSTNAME);

    if (shouldSaveConfig) {
        // TRIM dei valori per rimuovere spazi indesiderati
        String wkey = trimString(custom_wkey.getValue());
        String city = trimString(custom_city.getValue());
        String country = trimString(custom_country.getValue());
        String tz = trimString(custom_tz.getValue());
        
        strlcpy(configManager.data.weatherKey, wkey.c_str(), sizeof(configManager.data.weatherKey));
        strlcpy(configManager.data.weatherCity, city.c_str(), sizeof(configManager.data.weatherCity));
        strlcpy(configManager.data.weatherCountry, country.c_str(), sizeof(configManager.data.weatherCountry));
        strlcpy(configManager.data.timezone, tz.c_str(), sizeof(configManager.data.timezone));
        
        Serial.printf("Salvati: City='%s' Country='%s'\n", city.c_str(), country.c_str());

        configManager.saveConfig();

        // Nuova rete: al prossimo avvio il display la passa anche al rele'.
        relay_prov_request_after_boot();

        // Dopo il portale il suo web server puo' tenere ancora occupata la porta 80
        // (AsyncTCP "bind error -8": interfaccia web del termostato non disponibile).
        // Un riavvio riparte pulito con le nuove credenziali.
        Serial.println("Configurazione salvata: riavvio...");
        ui_splash_show_status("Configurazione salvata: riavvio...");
        delay(1000);
        ESP.restart();
    }

    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    setenv("TZ", configManager.data.timezone, 1);
    tzset();

    network_start_mdns();

    return true;
}

void wifi_reset_settings() {
    network_stop_mdns();
    WiFiManager wm;
    wm.resetSettings();
    Serial.println("Impostazioni WiFi cancellate.");
    delay(1000);
    ESP.restart();
}
