# CronoJ – Cronotermostato smart ESP32-S3 (JC8048W550)

Cronotermostato basato su ESP32-S3 con display touch JC8048W550 (800x480) e interfaccia LVGL 9. Comanda la caldaia tramite un relè remoto ESP-01S in Wi-Fi, con programmazione settimanale, meteo, impegni, MQTT, InfluxDB e aggiornamento firmware via rete.

## Caratteristiche principali

### Display
- Home con data e ora, temperatura interna come elemento principale, umidità, pressione, meteo di oggi e domani e sfondo che cambia con il meteo.
- **Prossime accensioni** di oggi e domani, mostrate come "pillole" orarie.
- **Pulsante principale** con quattro stati:
  - in fascia e acceso: "Riscaldamento acceso fino alle HH:MM";
  - temperatura raggiunta (verde);
  - boost in corso;
  - fuori fascia.

  Il tocco avvia il boost oppure spegne. "Spegni" salta solo la fascia in corso: alla sua fine il programma riprende da solo.
- **Programmazione settimanale** con fasce da 30 minuti e copia tra giorni.
- **Impegni**: promemoria con data, gestibili anche dalla pagina web.
- **Setup**:
  - riquadri Display e Relè con rete, IP, gateway, stato, uscita e qualità del segnale Wi-Fi;
  - pulsanti *Wi-Fi con WPS*, *Configura relè* e *Reset Wi-Fi*.
- Attenuazione dello schermo dopo 5 minuti di inattività: il primo tocco riaccende soltanto.
- Lettere accentate italiane nei font (`src/font_it.c`).

### Sicurezza del riscaldamento
- **Guasto sensori:** senza letture AHT20 valide e plausibili per 60 s il riscaldamento si spegne e accensioni e boost vengono rifiutati. I sensori si reinizializzano ogni 30 s; il BMP280 (pressione) è facoltativo.
- **Durata massima:** dopo 4 ore di accensione continua scatta una pausa forzata di 20 minuti.
- **Keepalive:** mentre scalda, il display ripete `/on` al relè ogni minuto. Il relè si spegne da solo se non riceve comandi per 5 minuti (display bloccato, riavviato o senza rete).
- **Allarmi:** compaiono su schermo, pagina web, syslog e InfluxDB. Con sensori guasti non vengono pubblicate temperature finte.
- **Soglie:** sono configurabili in `include/config.h`, sezione "SICUREZZA RISCALDAMENTO".

### Rete e integrazioni
- Relè remoto ESP-01S trovato in automatico (broadcast UDP `RELAY_HERE_V1` sulla porta 9876).
- **Comandi al relè firmati:**
  1. il display chiede una sfida al relè (`/nonce`);
  2. firma il comando con HMAC-SHA256 e la chiave condivisa.

  Le sfide valgono una sola volta e per 10 s: un comando intercettato non si può ripetere.
- **Configurazione Wi-Fi:**
  - dal telefono (portale, con QR code) oppure con il **tasto WPS** del router;
  - con una nuova rete, il display configura da solo anche il relè.
- Pagina web (stato, configurazione, programma, impegni, OTA).
- MQTT, InfluxDB e syslog.
- mDNS: `cronoj.local`.
- Aggiornamento firmware via rete per display e relè.

## Struttura

| Percorso | Contenuto |
|---|---|
| `src/main.cpp` | loop principale, task meteo, watchdog, integrazione dei moduli |
| `src/ui.cpp` | interfaccia LVGL (home, programma, impegni, setup, splash) |
| `src/thermostat.cpp` | logica del termostato, sicurezza, relè (discovery, comandi firmati) |
| `src/wifi_provision.cpp` | WPS e configurazione del relè tramite la rete `Relay_Setup` |
| `src/network_manager.cpp` | connessione Wi-Fi e portale di configurazione non bloccante |
| `src/web_interface.cpp` | pagina web, API e OTA via web |
| `src/ota_manager.cpp` | OTA da PlatformIO (espota) |
| `src/config_manager.cpp` | configurazione in LittleFS (`/config.json`) |
| `src/font_it.c` | font con lettere accentate (generato da `tools/gen_accents.py`) |
| `include/ui_theme.h` | palette dei colori e dichiarazioni dei font |
| `ESP-01S-SlaveRelay/` | firmware del relè remoto (progetto PlatformIO separato) |

## Requisiti

### Hardware
- Board JC8048W550 (ESP32-S3 + display touch RGB).
- Sensori I2C AHT20 (temperatura e umidità) e, facoltativo, BMP280 (pressione).
- Modulo relè ESP-01S (ESP8266) collegato alla caldaia.
- Rete Wi-Fi a **2,4 GHz**: né l'ESP32 né l'ESP8266 vedono le reti a 5 GHz.

### Software
- Visual Studio Code con l'estensione PlatformIO.

## Configurazione

### Segreti

I file `secrets.h` sono esclusi da git. Prima della prima build creali dai modelli e inserisci i valori reali:

```powershell
Copy-Item include/secrets.h.example include/secrets.h
```

```powershell
Copy-Item ESP-01S-SlaveRelay/src/secrets.h.example ESP-01S-SlaveRelay/src/secrets.h
```

| Valore | Dove | Note |
|---|---|---|
| `RELAY_CMD_KEY` | display e relè, **identica** | chiave per firmare i comandi `/on` e `/off` |
| `RELAY_SETUP_AP_PASSWORD` | display e relè, **identica** | password della rete `Relay_Setup` (min. 8 caratteri) |
| `RELAY_OTA_PASSWORD` | solo relè | aggiornamento del relè via rete |
| `INFLUXDB_*` | solo display | URL, token, organizzazione e bucket |

Genera chiave e password a caso, ad esempio in PowerShell 7:

```powershell
-join ([Security.Cryptography.RandomNumberGenerator]::GetBytes(32) | % { '{0:x2}' -f $_ })
```

Se `RELAY_CMD_KEY` è diversa sui due firmware il relè rifiuta i comandi (HTTP 403) e la caldaia resta spenta. Quando la cambi, aggiorna relè e display uno subito dopo l'altro.

### Parametri in `include/config.h`
- `DEVICE_HOSTNAME` (default `cronoj`).
- `RELAY_PIN` (`-1` = solo relè remoto), `DEFAULT_REMOTE_RELAY_IP`, `DISCOVERY_PORT`.
- `TARGET_HEAT_ON` / `TARGET_HEAT_OFF` (22 °C in fascia, 16 °C fuori) e `TEMP_HYSTERESIS`.
- Soglie di sicurezza: sezione "SICUREZZA RISCALDAMENTO".
- Schermo: `DISPLAY_BRIGHTNESS_ACTIVE`, `DISPLAY_BRIGHTNESS_DIM`, `DISPLAY_DIM_AFTER_MS`.
- Rete di configurazione: `WIFI_SETUP_AP_SSID`, `WIFI_SETUP_AP_PASSWORD`, `WIFI_SETUP_PORTAL_TIMEOUT_S`.
- `MQTT_*`, `SYSLOG_*`.
- Credenziali OTA: `OTA_WEB_USERNAME`, `OTA_WEB_PASSWORD`, `OTA_ARDUINO_PASSWORD`, `OTA_ARDUINO_PORT`.

Configurazione salvata in LittleFS e modificabile da portale o pagina web: Wi-Fi, OpenWeather (chiave, città, paese), fuso orario, InfluxDB, programma settimanale, impegni.

## Primo avvio e Wi-Fi

Se il display non ha una rete salvata apre la schermata di configurazione (per 3 minuti, poi prosegue senza rete):

- **Con il telefono:** collegati alla rete `Termostato_Setup` (direttamente o con il QR code) e scegli la tua rete nella pagina che si apre (oppure `http://192.168.4.1`).
- **Con il WPS:** tocca **Configura con WPS** e premi entro 2 minuti il tasto WPS del router.

Ricevuta la rete il termostato si riavvia. Se il relè non compare sulla rete entro 20 secondi, il display gli passa nome e password tramite la rete `Relay_Setup` e mostra l'avanzamento.

Dalla pagina **Setup**:

- **Wi-Fi con WPS:** cambia rete senza reset. Se non riesce, il termostato torna alla rete precedente.
- **Configura relè:** passa la rete al relè quando è in configurazione.
- **Reset Wi-Fi:** cancella la rete salvata.

## Relè ESP-01S (`ESP-01S-SlaveRelay/`)

Firmware 1.4. Uscita su GPIO0 (attiva bassa); LED blu su GPIO2.

| Endpoint | Descrizione |
|---|---|
| `GET /status` | `{"status":"ON\|OFF","rssi":-70,"uptime":123,"fw":"1.4"}` |
| `GET /nonce` | sfida monouso per il prossimo comando |
| `GET /on?n=<sfida>&sig=<firma>` | accende (firma = HMAC-SHA256 di `on\|<sfida>`) |
| `GET /off?n=<sfida>&sig=<firma>` | spegne (firma = HMAC-SHA256 di `off\|<sfida>`) |

Il relè si spegne da solo se resta acceso senza `/on` per 5 minuti.

### Configurazione della rete
Senza una rete valida il relè apre la rete **`Relay_Setup`**, protetta da `RELAY_SETUP_AP_PASSWORD`, per 3 minuti, poi si riavvia e la riapre. Mentre è aperta, il LED resta acceso fisso.

Per rimettere in configurazione un relè già collegato:

1. Accendilo e spegnilo **3 volte**, lasciandolo acceso **meno di 3 secondi** ogni volta (il LED lampeggia).
2. Alla terza accensione lascialo acceso.
3. Sul display tocca **Configura relè**.

### Primo caricamento (seriale)
Serve un adattatore USB-seriale per ESP-01, con GPIO0 collegato a GND durante il caricamento:

```powershell
pio run -d ESP-01S-SlaveRelay -e esp01_1m -t upload
```

Gli adattatori con chip CH340 contraffatto possono essere bloccati dai driver Windows recenti. In quel caso carica da Linux:

```bash
esptool --chip esp8266 --port /dev/ttyUSB0 --baud 115200 write_flash 0x0 firmware.bin
```

Dopo il caricamento togli il collegamento GPIO0–GND e riavvia il modulo.

### Aggiornamento via rete
Il firmware 1.2 e successivi si aggiornano via rete (porta 8266). La password è `RELAY_OTA_PASSWORD`, passata come variabile d'ambiente. Durante l'aggiornamento il relè resta spento.

```powershell
$env:RELAY_OTA_PASSWORD = "..."
```

```powershell
pio run -d ESP-01S-SlaveRelay -e esp01_1m_ota -t upload --upload-port <IP del relè>
```

## Display: build e caricamento

```powershell
pio run -e jc8048w550 -t upload
```

### OTA via pagina web
Nella scheda Setup della pagina web:

1. inserisci utente e password OTA;
2. scegli il file `.bin`;
3. avvia l'upload.

Endpoint: `POST /api/ota` con Basic Auth.

```powershell
curl.exe -u "admin:<OTA_WEB_PASSWORD>" -X POST -F "firmware=@.pio/build/jc8048w550/firmware.bin" http://cronoj.local/api/ota
```

### OTA da PlatformIO (espota)
Usa l'ambiente `jc8048w550_ota` e imposta prima:

- `JC8048W550_OTA_PASS`: password OTA (`OTA_ARDUINO_PASSWORD`);
- `JC8048W550_OTA_HOST`: IP del **PC** sulla stessa rete (non quello del display).

```powershell
$env:JC8048W550_OTA_PASS = "..."
```

```powershell
$env:JC8048W550_OTA_HOST = "192.168.1.200"
```

```powershell
pio run -e jc8048w550_ota -t upload
```

## Lettere accentate

I font LVGL di serie non hanno le lettere accentate. `src/font_it.c` contiene solo È à è é ì ò ù e per tutto il resto rimanda ai font Montserrat. Per aggiungere caratteri modifica e rilancia il generatore:

```powershell
python tools/gen_accents.py
```

## API web

| Metodo | Percorso | Descrizione |
|---|---|---|
| GET | `/api/status` | temperatura, umidità, pressione, obiettivo, relè, stato dei sensori e della sicurezza |
| GET / POST | `/api/config` | configurazione |
| GET / POST | `/api/schedule` | programma settimanale |
| GET | `/api/impegni` | elenco impegni |
| POST | `/api/impegni` | nuovo impegno: `{"date":"YYYY-MM-DD","text":"..."}` (max 200 byte, max 40 impegni) |
| DELETE | `/api/impegni?id=<id>` | elimina un impegno |
| POST | `/api/ota` | aggiornamento firmware (Basic Auth) |

## MQTT

I valori pubblicati sono conservati dal broker (retain): dopo un riavvio Home Assistant ritrova subito l'ultimo stato.

| Topic | Direzione | Contenuto |
|---|---|---|
| `home/thermostat/temperature` | pubblicato | temperatura interna |
| `home/thermostat/humidity` | pubblicato | umidità in % |
| `home/thermostat/target` | pubblicato | obiettivo attuale |
| `home/thermostat/mode` | pubblicato | `auto` (programma), `heat` (acceso o obiettivo manuale), `off` |
| `home/thermostat/action` | pubblicato | `heating`, `idle`, `off` |
| `home/thermostat/availability` | pubblicato | `online`, oppure `offline` se il display sparisce (LWT) |
| `home/thermostat/state` | pubblicato | uscita del relè: `heating` / `off` (storico) |
| `home/thermostat/target/set` | ricevuto | obiettivo manuale (10–35 °C), passa in `heat` |
| `home/thermostat/mode/set` | ricevuto | `auto`, `heat`, `off` |

`off` da MQTT resta attivo finché non arriva `auto`. È diverso dal pulsante "Spegni" sul display, che salta solo la fascia in corso.

## Home Assistant e Google Home

Il termostato si integra in Home Assistant come entità `climate` MQTT. Da lì può essere esposto a Google Home, con l'integrazione Google Assistant o con Home Assistant Cloud. In `configuration.yaml`:

```yaml
mqtt:
  climate:
    - name: "Termostato Sala"
      unique_id: "termostato_esp32_sala"
      current_temperature_topic: "home/thermostat/temperature"
      current_humidity_topic: "home/thermostat/humidity"
      temperature_state_topic: "home/thermostat/target"
      temperature_command_topic: "home/thermostat/target/set"
      mode_state_topic: "home/thermostat/mode"
      mode_command_topic: "home/thermostat/mode/set"
      action_topic: "home/thermostat/action"
      availability_topic: "home/thermostat/availability"
      min_temp: 15
      max_temp: 30
      temp_step: 0.5
      modes:
        - "auto"
        - "heat"
        - "off"
```

Da Google Home si sceglie tra automatico (programma settimanale), riscaldamento (con l'obiettivo impostato) e spento. La temperatura esterna mostrata da Google viene dal meteo di Google, non dal termostato.

## Meteo

Il display scarica ogni 30 minuti le previsioni OpenWeather (`/data/2.5/forecast`) per la città e il paese impostati nella configurazione. Le previsioni sono a passi di 3 ore: per "oggi" il display mostra quella più vicina, quindi non è una misura dal vivo.

## Risoluzione dei problemi

- **Relè offline:**
  - controlla `http://<IP relè>/status` e il segnale nella pagina Setup (sotto -80 dBm avvicinalo al router);
  - il relè deve stare sulla stessa rete a 2,4 GHz del display.
- **Il relè non esegue i comandi** (log "firma rifiutata"): `RELAY_CMD_KEY` è diversa tra display e relè.
- **"Rete Relay_Setup non trovata":** il relè è già collegato oppure spento. Per riconfigurarlo usa le 3 accensioni rapide.
- **WPS non riuscito:** controlla che il WPS sia attivo sul router e che nessun altro dispositivo lo stia usando nello stesso momento.
- **OTA del display non parte:**
  - verifica che `cronoj.local` risolva;
  - imposta `JC8048W550_OTA_HOST`;
  - controlla la password e il firewall del PC.
- **Tearing o artefatti:** controlla i flag del display in `platformio.ini`.

## Sicurezza

- I comandi al relè sono firmati, ma `/status` resta leggibile da tutta la rete locale.
- Il broker MQTT è configurato senza utente né password (`MQTT_USER` e `MQTT_PASS` vuoti): chi è sulla rete locale può cambiare obiettivo e modalità. Se la rete non è fidata, proteggi il broker.
- Prima della messa in esercizio cambia tutte le password OTA di default in `include/config.h`.
- Non esporre display e relè su Internet: usa una VPN per l'accesso da fuori.

## Licenza

Progetto distribuito con licenza `PolyForm-Noncommercial-1.0.0` (vedi `LICENSE`). Uso commerciale non consentito senza accordo separato con l'autore.
