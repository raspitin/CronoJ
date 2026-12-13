#include "mqtt_manager.h"
#include "config.h"
#include "thermostat.h"
#include <WiFi.h>
#include <PubSubClient.h>

extern Thermostat thermo;
WiFiClient espClient;
PubSubClient mqttClient(espClient); // <--- RINOMINATO DA client A mqttClient

unsigned long lastReconnectAttempt = 0;

void callback(char* topic, byte* payload, unsigned int length) {
    String message;
    for (int i = 0; i < length; i++) {
        message += (char)payload[i];
    }
    Serial.printf("MQTT Rx [%s]: %s\n", topic, message.c_str());

    // Cambio Target Temperatura da remoto
    if (String(topic) == MQTT_TOPIC_SET) {
        float newTarget = message.toFloat();
        if (newTarget > 10 && newTarget < 35) {
            thermo.setTarget(newTarget);
            Serial.printf("MQTT target manuale impostato: %.1f\n", newTarget);
        }
    }
    // Modalita' da remoto: heat/off/auto
    else if (String(topic) == MQTT_TOPIC_MODE) {
        if (message == "heat") thermo.setControlMode(Thermostat::ControlMode::FORCE_HEAT);
        else if (message == "off") thermo.setControlMode(Thermostat::ControlMode::FORCE_OFF);
        else if (message == "auto") thermo.setControlMode(Thermostat::ControlMode::AUTO);
    }
    // La nuova modalita' si vede subito in Home Assistant / Google Home
    // (obiettivo e uscita si aggiornano al giro successivo del termostato).
    mqtt_publish_state(thermo.getCurrentTemp(), thermo.getTarget(), thermo.isHeatingState());
}

boolean reconnect() {
    // Testamento (LWT): se il display sparisce, il broker pubblica "offline"
    // e Home Assistant mostra il termostato come non disponibile.
    if (mqttClient.connect("ESP32Thermostat", MQTT_USER, MQTT_PASS,
                           MQTT_TOPIC_AVAIL, 0, true, "offline")) {
        Serial.println("MQTT Connesso");
        mqttClient.publish(MQTT_TOPIC_AVAIL, "online", true);
        // Sottoscrizione ai comandi
        mqttClient.subscribe(MQTT_TOPIC_SET);
        mqttClient.subscribe(MQTT_TOPIC_MODE);
        mqtt_publish_state(thermo.getCurrentTemp(), thermo.getTarget(), thermo.isHeatingState());
    }
    return mqttClient.connected();
}

bool mqtt_is_connected() {
    return mqttClient.connected();
}

void mqtt_setup() {
    mqttClient.setServer(MQTT_SERVER, MQTT_PORT); // <--- mqttClient
    mqttClient.setCallback(callback);             // <--- mqttClient
}

void mqtt_loop() {
    if (!mqttClient.connected()) { // <--- mqttClient
        long now = millis();
        if (now - lastReconnectAttempt > 5000) {
            lastReconnectAttempt = now;
            if (reconnect()) {
                lastReconnectAttempt = 0;
            }
        }
    } else {
        mqttClient.loop(); // <--- mqttClient
    }
}

void mqtt_publish_state(float currentTemp, float targetTemp, bool isHeating) {
    if (!mqttClient.connected()) return; // <--- mqttClient
    
    // Con retain: dopo un riavvio Home Assistant ritrova subito l'ultimo stato.
    // Con sensori guasti non pubblicare valori finti (0.0)
    if (thermo.isSensorOk()) {
        mqttClient.publish(MQTT_TOPIC_TEMP, String(currentTemp, 1).c_str(), true);
        mqttClient.publish(MQTT_TOPIC_HUMIDITY, String(thermo.getHumidity(), 0).c_str(), true);
    }

    mqttClient.publish(MQTT_TOPIC_TARGET, String(targetTemp, 1).c_str(), true);
    mqttClient.publish(MQTT_TOPIC_STATE, isHeating ? "heating" : "off");  // storico: uscita del rele'

    // Modalita' come la intende Home Assistant: il programma e' "auto",
    // obiettivo manuale o acceso forzato sono "heat", spento forzato "off".
    const char *mode = "auto";
    switch (thermo.getControlMode()) {
        case Thermostat::ControlMode::FORCE_OFF:     mode = "off";  break;
        case Thermostat::ControlMode::FORCE_HEAT:
        case Thermostat::ControlMode::MANUAL_TARGET: mode = "heat"; break;
        default: break;
    }
    mqttClient.publish(MQTT_TOPIC_MODE_STATE, mode, true);
    mqttClient.publish(MQTT_TOPIC_ACTION,
                       isHeating ? "heating" : (strcmp(mode, "off") == 0 ? "off" : "idle"), true);
}
