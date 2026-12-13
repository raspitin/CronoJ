#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <WiFiUdp.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <bearssl/bearssl.h>
#include "secrets.h"

#ifndef RELAY_CMD_KEY
#error "Definire RELAY_CMD_KEY in secrets.h (uguale a quella del display)"
#endif

#define RELAY_FW_VERSION "1.4"
#define RELAY_HOSTNAME "cronoj-rele"
#define SETUP_AP_SSID "Relay_Setup"

// LED blu dell'ESP-01S (GPIO2, attivo basso): lampeggia nei primi secondi
// dopo l'accensione, acceso fisso mentre la rete Relay_Setup e' aperta.
#define LED_PIN 2

// 3 accensioni rapide (spento entro RESET_WINDOW_MS dall'accensione) cancellano
// la rete salvata: il rele' riapre Relay_Setup e il display puo' riconfigurarlo.
#define RESET_WINDOW_MS 4000UL
#define RESET_CYCLES 3
#define EEPROM_MAGIC 0xC5

#define RELAY_PIN 0
#define DISCOVERY_PORT 9876
#define DISCOVERY_MSG "RELAY_HERE_V1"

// FAILSAFE: se il rele' e' acceso e non arriva un nuovo "/on" entro questo tempo
// (display bloccato, riavviato o senza rete), il rele' si spegne da solo.
// Il display ripete "/on" ogni RELAY_KEEPALIVE_INTERVAL_MS (1 min).
#define FAILSAFE_TIMEOUT_MS (5UL * 60UL * 1000UL)

ESP8266WebServer server(80);
WiFiUDP udp;

unsigned long lastBroadcast = 0;
unsigned long lastOnCommandMs = 0;
bool relayOn = false;

void setRelay(bool on) {
  digitalWrite(RELAY_PIN, on ? LOW : HIGH); // LOW = attivo
  relayOn = on;
}

// ---------------------------------------------------------------------------
//  Comandi firmati. Il display chiede una sfida (GET /nonce), poi invia
//  /on?n=<sfida>&sig=<HMAC-SHA256(chiave, "on|<sfida>")> (idem per "off").
//  Ogni sfida vale una sola volta e per NONCE_TTL_MS: un comando intercettato
//  sulla rete non si puo' ripetere, e senza la chiave non se ne creano di nuovi.
// ---------------------------------------------------------------------------
#define NONCE_SLOTS 4
#define NONCE_TTL_MS 10000UL

struct Nonce { char hex[33]; unsigned long ms; bool used; };
Nonce nonces[NONCE_SLOTS];
uint8_t nextNonce = 0;

static void toHex(const uint8_t *in, size_t len, char *out) {
  static const char h[] = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) { out[2 * i] = h[in[i] >> 4]; out[2 * i + 1] = h[in[i] & 0x0F]; }
  out[2 * len] = '\0';
}

void handleNonce() {
  uint8_t rnd[16];
  for (size_t i = 0; i < sizeof(rnd); i += 4) {
    const uint32_t r = ESP.random();   // generatore hardware dell'ESP8266
    memcpy(rnd + i, &r, 4);
  }
  Nonce &n = nonces[nextNonce];
  nextNonce = (nextNonce + 1) % NONCE_SLOTS;
  toHex(rnd, sizeof(rnd), n.hex);
  n.ms = millis();
  n.used = false;
  server.send(200, "application/json", String("{\"nonce\":\"") + n.hex + "\"}");
}

// Verifica sfida e firma; consuma la sfida (anche se la firma e' sbagliata).
bool verifyCommand(const char *cmd) {
  const String n = server.arg("n");
  const String sig = server.arg("sig");
  if (n.length() != 32 || sig.length() != 64) return false;

  Nonce *found = nullptr;
  for (auto &x : nonces) {
    if (!x.used && x.hex[0] && n.equals(x.hex) && (millis() - x.ms) <= NONCE_TTL_MS) { found = &x; break; }
  }
  if (!found) return false;
  found->used = true;

  br_hmac_key_context kc;
  br_hmac_context hc;
  br_hmac_key_init(&kc, &br_sha256_vtable, RELAY_CMD_KEY, strlen(RELAY_CMD_KEY));
  br_hmac_init(&hc, &kc, 0);
  br_hmac_update(&hc, cmd, strlen(cmd));
  br_hmac_update(&hc, "|", 1);
  br_hmac_update(&hc, n.c_str(), n.length());
  uint8_t mac[32];
  br_hmac_out(&hc, mac);
  char expected[65];
  toHex(mac, sizeof(mac), expected);

  // Confronto a tempo costante
  uint8_t diff = 0;
  String s = sig;
  s.toLowerCase();
  for (int i = 0; i < 64; i++) diff |= (uint8_t)(expected[i] ^ s[i]);
  return diff == 0;
}

void handleOn() {
  if (!verifyCommand("on")) {
    server.send(403, "application/json", "{\"error\":\"firma non valida\"}");
    return;
  }
  setRelay(true);
  lastOnCommandMs = millis();
  server.send(200, "application/json", "{\"status\":\"ON\"}");
}

void handleOff() {
  if (!verifyCommand("off")) {
    server.send(403, "application/json", "{\"error\":\"firma non valida\"}");
    return;
  }
  setRelay(false);
  server.send(200, "application/json", "{\"status\":\"OFF\"}");
}

// Stato per il display: uscita, qualita' del segnale Wi-Fi, uptime, versione.
// "status" resta il primo campo: il display lo riconosce cercando "ON"/"OFF".
void handleStatus() {
  int state = digitalRead(RELAY_PIN);
  String s = (state == LOW) ? "ON" : "OFF";
  String json = "{\"status\":\"" + s + "\"";
  json += ",\"rssi\":" + String(WiFi.RSSI());
  json += ",\"uptime\":" + String(millis() / 1000UL);
  json += ",\"fw\":\"" RELAY_FW_VERSION "\"}";
  server.send(200, "application/json", json);
}

// Conta le accensioni brevi consecutive. Il conteggio si azzera se il rele'
// resta acceso oltre RESET_WINDOW_MS; alla terza accensione breve si cancella
// la rete salvata. Due scritture in flash per avvio: trascurabili.
void checkPowerCycleReset(WiFiManager &wm) {
  EEPROM.begin(4);
  uint8_t cnt = (EEPROM.read(0) == EEPROM_MAGIC) ? EEPROM.read(1) : 0;
  if (cnt < 250) cnt++;
  EEPROM.write(0, EEPROM_MAGIC);
  EEPROM.write(1, cnt);
  EEPROM.commit();
  Serial.printf("Accensione %u/%u\n", cnt, RESET_CYCLES);

  if (cnt >= RESET_CYCLES) {
    EEPROM.write(1, 0);
    EEPROM.commit();
    EEPROM.end();
    Serial.println("3 accensioni rapide: rete salvata cancellata, apro " SETUP_AP_SSID);
    wm.resetSettings();
    return;
  }

  // Finestra di conteggio: se l'alimentazione si interrompe ora, il conteggio resta.
  const unsigned long t0 = millis();
  while (millis() - t0 < RESET_WINDOW_MS) {
    digitalWrite(LED_PIN, ((millis() / 150) % 2) ? HIGH : LOW);
    delay(10);
  }
  digitalWrite(LED_PIN, HIGH);
  EEPROM.write(1, 0);
  EEPROM.commit();
  EEPROM.end();
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  setRelay(false); // Default OFF
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  WiFiManager wm;
  // Rimuoviamo config statica per usare DHCP (più flessibile con Auto-Discovery)
  // wm.setSTAStaticIPConfig(...); <--- RIMOSSO
  wm.setConfigPortalTimeout(180);
  wm.setAPCallback([](WiFiManager *) { digitalWrite(LED_PIN, LOW); });

  checkPowerCycleReset(wm);

  // La rete di configurazione e' protetta: il display ci invia la password di casa.
#ifdef RELAY_SETUP_AP_PASSWORD
  const bool connected = wm.autoConnect(SETUP_AP_SSID, RELAY_SETUP_AP_PASSWORD);
#else
  const bool connected = wm.autoConnect(SETUP_AP_SSID);
#endif
  digitalWrite(LED_PIN, HIGH);
  if (!connected) {
    ESP.restart();
  }

  server.on("/on", handleOn);
  server.on("/off", handleOff);
  server.on("/status", handleStatus);
  server.on("/nonce", handleNonce);
  server.begin();

  // Avvia UDP per Discovery
  udp.begin(DISCOVERY_PORT);

  // Aggiornamento firmware via rete (porta 8266), solo con password.
#ifdef RELAY_OTA_PASSWORD
  ArduinoOTA.setHostname(RELAY_HOSTNAME);
  ArduinoOTA.setPassword(RELAY_OTA_PASSWORD);
  // Durante l'aggiornamento il rele' resta spento.
  ArduinoOTA.onStart([]() { setRelay(false); });
  ArduinoOTA.begin();
  Serial.println("OTA attivo: " RELAY_HOSTNAME);
#else
  Serial.println("OTA disattivato: definire RELAY_OTA_PASSWORD in secrets.h");
#endif

  Serial.println("Relè Pronto. IP: " + WiFi.localIP().toString());
}

void loop() {
  server.handleClient();
#ifdef RELAY_OTA_PASSWORD
  ArduinoOTA.handle();
#endif

  // Failsafe: nessun "/on" recente dal display -> spegni.
  if (relayOn && (millis() - lastOnCommandMs) > FAILSAFE_TIMEOUT_MS) {
    setRelay(false);
    Serial.println("FAILSAFE: nessun comando dal display, rele' spento");
  }

  // Invia "Sono Qui" ogni 2 secondi
  if (millis() - lastBroadcast > 2000) {
    // Broadcast IP: 255.255.255.255 invia a tutti nella rete locale
    udp.beginPacket(IPAddress(255,255,255,255), DISCOVERY_PORT);
    udp.write(DISCOVERY_MSG);
    udp.endPacket();
    lastBroadcast = millis();
  }
}