#include "thermostat.h"
#include "config.h"
#include "config_manager.h"
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include "secrets.h"
#include <time.h>
#include <mbedtls/md.h>

#ifndef RELAY_CMD_KEY
#error "Definire RELAY_CMD_KEY in secrets.h (uguale a quella del rele')"
#endif

#define SENSOR_READ_INTERVAL 2000 
#define RELAY_TIMEOUT_MS 15000 
#define HEARTBEAT_INTERVAL (60 * 1000)
#define RELAY_STATUS_CHECK_INTERVAL_MS 5000
#define RELAY_CMD_MIN_GAP_MS 500
#define DISCOVERY_RETRY_INTERVAL_MS 5000

// Pin I2C per i SENSORI (Usiamo Wire1 per non confliggere con il Touch su Wire0)
#define I2C_SDA_PIN 17  
#define I2C_SCL_PIN 18

// --- MODIFICA CRITICA NEL COSTRUTTORE ---
// Inizializziamo 'bmp' passando il puntatore a &Wire1 nella lista di inizializzazione
Thermostat::Thermostat() : bmp(&Wire1) {
    #ifdef RELAY_PIN
    if (RELAY_PIN >= 0) {
        pinMode(RELAY_PIN, OUTPUT);
        digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? HIGH : LOW);
    }
    #endif
    
    _relayIP.fromString(DEFAULT_REMOTE_RELAY_IP);

    last_read_time = 0;
    cached_temp = 0.0;
    cached_hum = 0.0;
    cached_press = 0.0;
}

void Thermostat::setup() {
    _discoveryUdp.begin(DISCOVERY_PORT);

    // --- INIZIALIZZAZIONE I2C SUI SENSORI (WIRE1) ---
    // Usiamo Wire1 per evitare il conflitto con il Touch (che usa Wire su 19/20).
    // setPins evita di fare begin() qui: il primo begin lo fa la libreria sensori.
    Wire1.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
    delay(50);

    _sensorsSetupDone = true;
    initSensors();
    readSensors();
}

void Thermostat::initSensors() {
    _lastSensorInitAttemptMs = millis();

    if (!_ahtReady) {
        // Passiamo &Wire1 anche all'AHT20
        _ahtReady = aht.begin(&Wire1);
    }

    if (!_bmpReady) {
        // Il BMP280 è già stato legato a &Wire1 nel costruttore
        uint8_t bmp_addr = 0;
        Wire1.beginTransmission(0x76);
        if (Wire1.endTransmission() == 0) {
            bmp_addr = 0x76;
        } else {
            Wire1.beginTransmission(0x77);
            if (Wire1.endTransmission() == 0) {
                bmp_addr = 0x77;
            }
        }
        _bmpReady = (bmp_addr != 0) ? bmp.begin(bmp_addr) : false;
    }
    Wire1.setClock(100000);

    if (_ahtReady && _bmpReady) {
        Serial.println("Sensori AHT20 e BMP280 OK su Wire1!");
    } else {
        Serial.println("ERRORE SENSORI I2C (Wire1)!");
        if (!_ahtReady) Serial.println("- AHT20 mancante: riscaldamento bloccato");
        if (!_bmpReady) Serial.println("- BMP280 mancante: pressione non disponibile");
    }
}

void Thermostat::readSensors() {
    const unsigned long now = millis();

    // Sensore mancante: ritenta periodicamente l'inizializzazione
    // (solo dopo setup(), che configura i pin di Wire1).
    if (_sensorsSetupDone && (!_ahtReady || !_bmpReady) &&
        (now - _lastSensorInitAttemptMs) >= SENSOR_REINIT_INTERVAL_MS) {
        initSensors();
    }
    if (!_ahtReady) return;

    if (now - last_read_time < SENSOR_READ_INTERVAL && last_read_time > 0) return;
    last_read_time = now;

    sensors_event_t humidity, temp;
    const bool read_ok = aht.getEvent(&humidity, &temp);
    const float t = temp.temperature;
    const float h = humidity.relative_humidity;

    // Accetta solo letture plausibili: altrimenti restano valide le ultime buone
    // finche' non scade SENSOR_STALE_TIMEOUT_MS (vedi isSensorOk()).
    if (read_ok && !isnan(t) && !isnan(h) &&
        t > SENSOR_TEMP_MIN_C && t < SENSOR_TEMP_MAX_C &&
        h >= 0.0f && h <= 100.0f) {
        cached_temp = t;
        cached_hum = h;
        this->currentTemp = cached_temp + configManager.data.tempOffset;
        this->currentHumidity = cached_hum;
        _hasValidReading = true;
        _lastValidReadMs = now;
    }

    if (_bmpReady) {
        const float p = bmp.readPressure() / 100.0F;
        if (!isnan(p) && p > 300.0f && p < 1100.0f) cached_press = p;
    }
}

bool Thermostat::isSensorOk() {
    readSensors();
    return _ahtReady && _hasValidReading &&
           (millis() - _lastValidReadMs) < SENSOR_STALE_TIMEOUT_MS;
}

bool Thermostat::isSafetyLockoutActive() {
    return _safetyLockout;
}

long Thermostat::getSafetyLockoutRemainingSeconds() {
    if (!_safetyLockout) return 0;
    const unsigned long elapsed = millis() - _safetyLockoutStartMs;
    if (elapsed >= HEATING_SAFETY_PAUSE_MS) return 0;
    return (long)((HEATING_SAFETY_PAUSE_MS - elapsed) / 1000UL);
}

float Thermostat::getCurrentTemp() {
    readSensors();
    if (isnan(this->currentTemp)) return 0.0;
    return this->currentTemp;
}

float Thermostat::getHumidity() {
    readSensors();
    if (isnan(this->currentHumidity)) return 0.0;
    return this->currentHumidity;
}

float Thermostat::getPressure() {
    readSensors();
    if (isnan(cached_press)) return 0.0;
    return cached_press;
}

bool Thermostat::isHeatingState() { 
    return isHeating; 
}

// ... Logica Discovery ...
void Thermostat::checkDiscovery() {
    int packetSize = _discoveryUdp.parsePacket();
    if (packetSize) {
        char packetBuffer[255];
        int len = _discoveryUdp.read(packetBuffer, 255);
        if (len > 0) packetBuffer[len] = 0;
        
        String msg = String(packetBuffer);
        if (msg.startsWith("RELAY_HERE_V1")) {
            _relayIP = _discoveryUdp.remoteIP();
            _relayOnline = true;
            _lastHeartbeat = millis();
        }
    }
}

void Thermostat::sendDiscovery() {
    if (WiFi.status() != WL_CONNECTED) return;
    _discoveryUdp.beginPacket(IPAddress(255,255,255,255), DISCOVERY_PORT);
    _discoveryUdp.print(DISCOVERY_PACKET_CONTENT);
    _discoveryUdp.endPacket();
}

void Thermostat::checkHeartbeat(bool force) {
    // Il rele' annuncia la sua presenza ogni 2 s; la ricerca attiva serve solo se
    // tace da piu' di HEARTBEAT_INTERVAL. Limite di frequenza: prima, con rele'
    // assente, partiva un broadcast a ogni ciclo del programma.
    const unsigned long now = millis();
    if (force ||
        ((now - _lastHeartbeat) > HEARTBEAT_INTERVAL &&
         (now - _lastDiscoverySentMs) >= DISCOVERY_RETRY_INTERVAL_MS)) {
        _lastDiscoverySentMs = now;
        sendDiscovery();
    }
    checkDiscovery();
    if (millis() - _lastHeartbeat > RELAY_TIMEOUT_MS) {
        _relayOnline = false;
    }
}

bool Thermostat::isRelayOnline() { return _relayOnline; }
String Thermostat::getRelayIP() { return _relayIP.toString(); }

bool Thermostat::queryRelayStatus(bool *is_on) {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Relè status check KO: WiFi non connesso");
        _relayOnline = false;
        return false;
    }

    HTTPClient http;
    String url = "http://" + _relayIP.toString() + "/status";
    http.setTimeout(1500);
    if (!http.begin(url)) {
        Serial.println("Relè status check KO: begin HTTP fallito");
        _relayOnline = false;
        return false;
    }

    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("Relè status check KO: HTTP %d\n", code);
        http.end();
        _relayOnline = false;
        return false;
    }

    const String payload = http.getString();
    http.end();

    bool parsed_on = (payload.indexOf("\"ON\"") >= 0);
    bool parsed_off = (payload.indexOf("\"OFF\"") >= 0);
    if (!parsed_on && !parsed_off) {
        Serial.println("Relè status check KO: payload non valido");
        _relayOnline = false;
        return false;
    }

    // Campi aggiuntivi (firmware rele' >= 1.2): segnale Wi-Fi e versione.
    const int rssi_pos = payload.indexOf("\"rssi\":");
    _relayRssi = (rssi_pos >= 0) ? payload.substring(rssi_pos + 7).toInt() : 0;
    const int fw_pos = payload.indexOf("\"fw\":\"");
    if (fw_pos >= 0) {
        const int fw_end = payload.indexOf('"', fw_pos + 6);
        _relayFw = (fw_end > fw_pos) ? payload.substring(fw_pos + 6, fw_end) : String();
    } else {
        _relayFw = "";
    }

    _relayOnline = true;
    _lastHeartbeat = millis();
    _lastRelayStatusCheckMs = millis();
    if (is_on) *is_on = parsed_on;
    return true;
}

int Thermostat::getRelayRssi() { return _relayOnline ? _relayRssi : 0; }
String Thermostat::getRelayFw() { return _relayFw; }

bool Thermostat::verifyRelayAvailability(bool force) {
    checkHeartbeat(force);
    if (!_relayOnline) return false;

    const unsigned long now = millis();
    if (!force && (now - _lastRelayStatusCheckMs) < RELAY_STATUS_CHECK_INTERVAL_MS) {
        return true;
    }

    bool relay_is_on = false;
    if (!queryRelayStatus(&relay_is_on)) return false;
    isHeating = relay_is_on;
    return true;
}

// Comando firmato per il rele' (firmware >= 1.4): sfida da GET /nonce, poi
// sig = HMAC-SHA256(RELAY_CMD_KEY, "<on|off>|<sfida>"). Restituisce la query
// "?n=...&sig=..." oppure "" se la sfida non arriva.
static String relay_signed_query(const IPAddress &ip, const char *cmd) {
    HTTPClient http;
    http.setTimeout(1500);
    if (!http.begin("http://" + ip.toString() + "/nonce")) return String();
    const int code = http.GET();
    const String payload = (code == HTTP_CODE_OK) ? http.getString() : String();
    http.end();
    const int p = payload.indexOf("\"nonce\":\"");
    if (code != HTTP_CODE_OK || p < 0) {
        Serial.printf("Comando relè KO: sfida non ricevuta (HTTP %d)\n", code);
        return String();
    }
    const String nonce = payload.substring(p + 9, p + 9 + 32);
    if (nonce.length() != 32) return String();

    String msg = String(cmd) + "|" + nonce;
    uint8_t mac[32];
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (mbedtls_md_hmac(md, (const unsigned char *)RELAY_CMD_KEY, strlen(RELAY_CMD_KEY),
                        (const unsigned char *)msg.c_str(), msg.length(), mac) != 0) {
        return String();
    }
    static const char h[] = "0123456789abcdef";
    char sig[65];
    for (int i = 0; i < 32; i++) { sig[2 * i] = h[mac[i] >> 4]; sig[2 * i + 1] = h[mac[i] & 0x0F]; }
    sig[64] = '\0';
    return "?n=" + nonce + "&sig=" + sig;
}

bool Thermostat::sendRelayCommand(const char *endpoint, bool expected_on) {
    if (!verifyRelayAvailability(true)) {
        Serial.println("Comando relè KO: relè non disponibile");
        return false;
    }

    const unsigned long now = millis();
    if ((now - _lastRelayCmdAttemptMs) < RELAY_CMD_MIN_GAP_MS) {
        delay(RELAY_CMD_MIN_GAP_MS - (now - _lastRelayCmdAttemptMs));
    }
    _lastRelayCmdAttemptMs = millis();

    const String query = relay_signed_query(_relayIP, endpoint + 1);   // "on" / "off"
    if (query.length() == 0) {
        _relayOnline = false;
        return false;
    }

    HTTPClient http;
    String url = "http://" + _relayIP.toString() + endpoint + query;
    http.setTimeout(1500);
    if (!http.begin(url)) {
        Serial.println("Comando relè KO: begin HTTP fallito");
        _relayOnline = false;
        return false;
    }

    const int code = http.GET();
    if (code == 403) {
        // Il rele' e' raggiungibile ma rifiuta la firma: non e' un problema di rete.
        Serial.printf("Comando relè KO: firma rifiutata (RELAY_CMD_KEY diversa?) endpoint=%s\n", endpoint);
        http.end();
        return false;
    }
    if (code != HTTP_CODE_OK) {
        Serial.printf("Comando relè KO: HTTP %d endpoint=%s\n", code, endpoint);
        http.end();
        _relayOnline = false;
        return false;
    }

    const String payload = http.getString();
    http.end();
    if ((expected_on && payload.indexOf("\"ON\"") < 0) ||
        (!expected_on && payload.indexOf("\"OFF\"") < 0)) {
        Serial.printf("Comando relè KO: ack non coerente endpoint=%s payload=%s\n", endpoint, payload.c_str());
        _relayOnline = false;
        return false;
    }

    bool status_on = false;
    if (!queryRelayStatus(&status_on)) return false;
    if (status_on != expected_on) {
        Serial.printf("Comando relè KO: stato finale inatteso endpoint=%s\n", endpoint);
        _relayOnline = false;
        return false;
    }

    Serial.printf("Comando relè OK: endpoint=%s stato=%s\n", endpoint, expected_on ? "ON" : "OFF");
    isHeating = expected_on;
    if (expected_on) _lastRelayKeepaliveMs = millis();
    return true;
}

// ... Logica Boost ...
bool Thermostat::startBoost(int minutes) {
    if (!isSensorOk() || _safetyLockout || !verifyRelayAvailability(true)) {
        _boostActive = false;
        _boostEndTime = 0;
        return false;
    }

    const bool needs_heat_now = (this->currentTemp < (TARGET_HEAT_ON - TEMP_HYSTERESIS));
    if (needs_heat_now && !startHeating()) {
        _boostActive = false;
        _boostEndTime = 0;
        return false;
    }

    _boostActive = true;
    _boostEndTime = time(NULL) + (minutes * 60);
    _controlMode = ControlMode::AUTO;
    _scheduleSkipUntil = 0;   // richiesta esplicita di calore: a fine boost riprende il programma
    return true;
}

bool Thermostat::stopBoost() {
    _boostActive = false;
    _boostEndTime = 0;
    return true;
}

bool Thermostat::isBoostActive() {
    if (_boostActive && time(NULL) > _boostEndTime) {
        _boostActive = false; 
    }
    return _boostActive;
}

long Thermostat::getBoostRemainingSeconds() {
    if (!isBoostActive()) return 0;
    return (long)difftime(_boostEndTime, time(NULL));
}

// Fine (epoch) della fascia di comfort in corso, 0 se adesso non si e' in fascia.
// Se la fascia arriva a mezzanotte e prosegue il giorno dopo, conta anche quella parte.
static time_t comfort_run_end(time_t now) {
    struct tm tmv;
    if (now < 1704067200 || !localtime_r(&now, &tmv)) return 0;
    const int day = (tmv.tm_wday + 6) % 7;
    const int slot = tmv.tm_hour * 2 + (tmv.tm_min >= 30 ? 1 : 0);
    const uint64_t slots = configManager.data.weekSchedule[day].timeSlots;
    if (((slots >> slot) & 1ULL) == 0ULL) return 0;
    int end = slot;
    while (end < 48 && ((slots >> end) & 1ULL) != 0ULL) end++;

    struct tm mid = tmv;
    mid.tm_hour = 0; mid.tm_min = 0; mid.tm_sec = 0; mid.tm_isdst = -1;
    time_t until = mktime(&mid) + (time_t)end * 1800;
    if (end == 48) {
        const uint64_t next = configManager.data.weekSchedule[(day + 1) % 7].timeSlots;
        int e2 = 0;
        while (e2 < 48 && ((next >> e2) & 1ULL) != 0ULL) e2++;
        until += (time_t)e2 * 1800;
    }
    return until;
}

// Pulsante "spegni" del display. Non e' piu' uno spegnimento permanente
// (FORCE_OFF restava attivo per giorni, con il programma sospeso): si torna
// in automatico e, se si e' in una fascia di accensione, la si salta fino
// alla sua fine; poi il programma riprende da solo.
void Thermostat::toggleOverride() {
    if (_controlMode == ControlMode::FORCE_OFF) {
        _controlMode = ControlMode::AUTO;   // spento da remoto (MQTT): riattiva il programma
        _scheduleSkipUntil = 0;
        return;
    }
    stopBoost();
    _controlMode = ControlMode::AUTO;
    const time_t now = time(NULL);
    const time_t until = comfort_run_end(now);
    if (until > now) {
        _scheduleSkipUntil = until;
        struct tm tmv;
        localtime_r(&until, &tmv);
        Serial.printf("Fascia saltata: riscaldamento spento fino alle %02d:%02d\n", tmv.tm_hour, tmv.tm_min);
    }
    if (isHeating) {
        (void)stopHeating();
    }
}

bool Thermostat::isScheduleSkipped() {
    if (_scheduleSkipUntil == 0) return false;
    if (time(NULL) >= _scheduleSkipUntil) {
        _scheduleSkipUntil = 0;
        return false;
    }
    return true;
}

time_t Thermostat::getScheduleSkipUntil() {
    return isScheduleSkipped() ? _scheduleSkipUntil : 0;
}

bool Thermostat::isOverrideActive() { return _controlMode != ControlMode::AUTO; }

void Thermostat::setControlMode(ControlMode mode) {
    _controlMode = mode;
    _scheduleSkipUntil = 0;
    if (mode != ControlMode::AUTO) {
        stopBoost();
    }
    if (mode == ControlMode::FORCE_OFF && isHeating) {
        (void)stopHeating();
    }
}

Thermostat::ControlMode Thermostat::getControlMode() const {
    return _controlMode;
}

const char *Thermostat::getControlModeName() const {
    switch (_controlMode) {
        case ControlMode::FORCE_OFF: return "off";
        case ControlMode::FORCE_HEAT: return "heat";
        case ControlMode::MANUAL_TARGET: return "manual";
        default: return "auto";
    }
}

bool Thermostat::startHeating() {
    // Mai accendere senza letture valide o durante la pausa di sicurezza.
    if (!isSensorOk() || _safetyLockout) {
        Serial.println("Accensione negata: sensori non validi o pausa di sicurezza attiva");
        return false;
    }
    #ifdef RELAY_PIN
    if (RELAY_PIN >= 0) {
        digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? LOW : HIGH);
        isHeating = true;
        return true;
    }
    #endif
    return sendRelayCommand("/on", true);
}

bool Thermostat::stopHeating() {
    #ifdef RELAY_PIN
    if (RELAY_PIN >= 0) {
        digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? HIGH : LOW);
        isHeating = false;
        return true;
    }
    #endif
    return sendRelayCommand("/off", false);
}

float Thermostat::getScheduledTarget() {
    time_t now; 
    time(&now);
    struct tm timeinfo;
    if(!localtime_r(&now, &timeinfo)) return TARGET_HEAT_OFF;

    int day = (timeinfo.tm_wday + 6) % 7; 
    int hour = timeinfo.tm_hour;
    int min = timeinfo.tm_min;
    int slotIndex = hour * 2 + (min >= 30 ? 1 : 0);
    
    bool isComfort = (configManager.data.weekSchedule[day].timeSlots >> slotIndex) & 1ULL;
    return isComfort ? TARGET_HEAT_ON : TARGET_HEAT_OFF;
}

// Spegnimento di sicurezza: tenta subito, poi al massimo ogni 5 s
// (evita di bloccare il ciclo se il rele' non risponde).
void Thermostat::forceOffThrottled(unsigned long now) {
    if (!isHeating) return;
    if (_lastForcedOffAttemptMs != 0 && (now - _lastForcedOffAttemptMs) < 5000UL) return;
    _lastForcedOffAttemptMs = now;
    (void)stopHeating();
}

void Thermostat::run() {
    readSensors();
    checkHeartbeat();
    (void)verifyRelayAvailability(false);
    const unsigned long now = millis();

    // Traccia da quanto tempo il riscaldamento e' acceso senza interruzioni.
    if (isHeating) {
        if (!_heatingTracked) {
            _heatingTracked = true;
            _heatingOnSinceMs = now;
        }
    } else {
        _heatingTracked = false;
    }

    // Fine della pausa di sicurezza.
    if (_safetyLockout && (now - _safetyLockoutStartMs) >= HEATING_SAFETY_PAUSE_MS) {
        _safetyLockout = false;
        Serial.println("SICUREZZA: pausa terminata, riprendo il controllo normale");
    }

    // 1) Guasto sensori: spegni e non decidere nulla sulla base di dati non validi.
    if (!isSensorOk()) {
        if (!_sensorFaultLogged) {
            Serial.println("SICUREZZA: letture sensore non valide, riscaldamento spento");
            _sensorFaultLogged = true;
        }
        stopBoost();
        forceOffThrottled(now);
        return;
    }
    if (_sensorFaultLogged) {
        Serial.println("SICUREZZA: letture sensore di nuovo valide");
        _sensorFaultLogged = false;
    }

    // 2) Accensione continua troppo lunga: spegni e avvia la pausa forzata.
    if (isHeating && _heatingTracked && (now - _heatingOnSinceMs) >= HEATING_MAX_CONTINUOUS_MS) {
        _safetyLockout = true;
        _safetyLockoutStartMs = now;
        Serial.printf("SICUREZZA: acceso da oltre %lu min, pausa forzata di %lu min\n",
                      HEATING_MAX_CONTINUOUS_MS / 60000UL, HEATING_SAFETY_PAUSE_MS / 60000UL);
        stopBoost();
        _lastForcedOffAttemptMs = 0;
        forceOffThrottled(now);
        return;
    }
    if (_safetyLockout) {
        forceOffThrottled(now);
        return;
    }

    // 3) Keepalive al rele' remoto: se il display si blocca, lo slave
    //    non riceve piu' "/on" e si spegne da solo dopo il suo timeout.
    if (RELAY_PIN < 0 && isHeating && (now - _lastRelayKeepaliveMs) >= RELAY_KEEPALIVE_INTERVAL_MS) {
        _lastRelayKeepaliveMs = now;
        (void)sendRelayCommand("/on", true);
    }

    const bool boostActive = isBoostActive();

    if (boostActive) {
        targetTemp = TARGET_HEAT_ON;
    } else {
        switch (_controlMode) {
            case ControlMode::FORCE_HEAT:
                targetTemp = TARGET_HEAT_ON;
                break;
            case ControlMode::FORCE_OFF:
                targetTemp = TARGET_HEAT_OFF;
                break;
            case ControlMode::MANUAL_TARGET:
                targetTemp = _manualTargetTemp;
                break;
            case ControlMode::AUTO:
            default:
                // Fascia saltata dal pulsante del display: spento fino alla sua fine
                targetTemp = isScheduleSkipped() ? TARGET_HEAT_OFF : getScheduledTarget();
                break;
        }
    }

    if (this->currentTemp < (targetTemp - TEMP_HYSTERESIS)) {
        if (!isHeating) startHeating();
    } 
    else if (this->currentTemp > (targetTemp + TEMP_HYSTERESIS)) {
        if (isHeating) stopHeating();
    }
}

void Thermostat::update(float temp) {
    this->currentTemp = temp;
}

void Thermostat::setTarget(float target) { 
    if (!isnan(target) && target >= 10.0f && target <= 35.0f) {
        _manualTargetTemp = target;
        _controlMode = ControlMode::MANUAL_TARGET;
        stopBoost();
    }
}

float Thermostat::getTarget() {
    if (isBoostActive()) return TARGET_HEAT_ON;
    if (_controlMode == ControlMode::MANUAL_TARGET) return _manualTargetTemp;
    return targetTemp;
}
