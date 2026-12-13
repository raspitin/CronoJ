#ifndef WIFI_PROVISION_H
#define WIFI_PROVISION_H

#include <Arduino.h>

// ---------------------------------------------------------------------------
//  Configurazione Wi-Fi con il tasto WPS del router (modalita' PBC).
//  Macchina a stati non bloccante: wps_tick() va chiamata spesso (loop o
//  portale di configurazione). In caso di errore si torna alla rete precedente.
// ---------------------------------------------------------------------------
enum class WpsState : uint8_t { Idle, Running, Connecting, Success, Failed };

void wps_begin();
void wps_cancel();
WpsState wps_tick();
WpsState wps_state();
uint32_t wps_remaining_s();      // secondi rimasti per premere il tasto sul router
const char *wps_message();
void wps_reset();                // Success/Failed -> Idle

// ---------------------------------------------------------------------------
//  Configurazione del rele': il display si collega alla rete "Relay_Setup"
//  che il rele' apre quando non ha una rete valida, gli invia nome e password
//  della rete di casa e poi torna sulla rete di casa.
// ---------------------------------------------------------------------------
enum class RelayProvState : uint8_t {
    Idle, WaitRelay, Scanning, Connecting, Sending, Reconnecting, WaitOnline, Done, Failed
};

bool relay_prov_available();     // false se in secrets.h manca RELAY_SETUP_AP_PASSWORD
void relay_prov_begin(bool automatic); // automatic: dopo una nuova configurazione Wi-Fi
void relay_prov_tick();
RelayProvState relay_prov_state();
bool relay_prov_busy();          // in corso (non Idle/Done/Failed)
bool relay_prov_automatic();
const char *relay_prov_message();
void relay_prov_reset();

// Richiesta persistente (NVS): al prossimo avvio configura il rele' se serve.
void relay_prov_request_after_boot();
bool relay_prov_take_boot_request();

#endif
