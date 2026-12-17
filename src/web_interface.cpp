#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Update.h>
#include <cstdlib>
#include <cmath>
#include "web_interface.h"
#include "config_manager.h"
#include "thermostat.h"
#include "config.h"
#include "ui.h"

extern Thermostat thermo;

AsyncWebServer server(80);

static bool restart_pending = false;
static unsigned long restart_at_ms = 0;

static const char *index_html = R"rawliteral(
<!DOCTYPE HTML><html>
<head>
  <title>Termostato Smart</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body { font-family: Arial, sans-serif; margin: 0; padding: 0; background-color: #f4f4f9; color: #333; }
    .header { background-color: #007bff; color: white; padding: 15px; text-align: center; }
    .tabs { display: flex; background: #ddd; }
    .tab { flex: 1; padding: 15px; text-align: center; cursor: pointer; border-bottom: 3px solid transparent; }
    .tab.active { border-bottom: 3px solid #007bff; background: #fff; font-weight: bold; }
    .content { padding: 20px; display: none; }
    .content.active { display: block; }
    .card { background: white; padding: 20px; border-radius: 8px; box-shadow: 0 2px 5px rgba(0,0,0,0.1); margin-bottom: 20px; }
    h2 { margin-top: 0; }
    label { display: block; margin-top: 10px; font-weight: bold; }
    input, select { width: 100%; padding: 8px; margin-top: 5px; box-sizing: border-box; border: 1px solid #ccc; border-radius: 4px; }
    button { background-color: #007bff; color: white; border: none; padding: 10px 20px; cursor: pointer; border-radius: 4px; margin-top: 15px; }
    button:hover { background-color: #0056b3; }

    .schedule-wrap { overflow-x: auto; }
    .schedule-grid { display: grid; grid-template-columns: 80px repeat(48, minmax(32px, 1fr)); gap: 2px; min-width: 1900px; }
    .sched-cell { height: 30px; border: 1px solid #eee; text-align: center; font-size: 10px; line-height: 30px; cursor: pointer; user-select: none; }
    .sched-header { font-weight: bold; background: #eee; }
    .sched-day { font-weight: bold; background: #eee; line-height: 30px; padding-left: 5px; }
    .mode-heat { background-color: #ffcccc; }
    .mode-off { background-color: #f0f0f0; }
    #ota_progress { width: 100%; height: 18px; margin-top: 10px; }
    #ota_status { margin-top: 8px; color: #555; }
    .imp-row { display: flex; align-items: center; gap: 12px; padding: 10px 0; border-bottom: 1px solid #eee; }
    .imp-date { min-width: 110px; font-weight: bold; color: #e67e22; }
    .imp-text { flex: 1; word-break: break-word; }
    .imp-row.past .imp-date, .imp-row.past .imp-text { color: #999; }
    button.del { background-color: #c0392b; margin-top: 0; padding: 6px 12px; }
    button.del:hover { background-color: #962d22; }
    #imp_status { margin-top: 8px; color: #555; }
  </style>
</head>
<body>
  <div class="header"><h1>Termostato Control</h1></div>
  <div class="tabs">
    <div class="tab active" onclick="openTab('dashboard', this)">Dashboard</div>
    <div class="tab" onclick="openTab('schedule', this)">Programma</div>
    <div class="tab" onclick="openTab('impegni', this)">Impegni</div>
    <div class="tab" onclick="openTab('setup', this)">Setup</div>
  </div>

  <div id="dashboard" class="content active">
    <div class="card">
      <h2>Stato Attuale</h2>
      <p>Temperatura: <span id="val_temp">--</span> &deg;C</p>
      <p>Target: <span id="val_target">--</span> &deg;C</p>
      <p>Umidit&agrave;: <span id="val_hum">--</span> %</p>
      <p>Pressione: <span id="val_press">--</span> hPa</p>
      <p>Stato Rel&egrave;: <span id="val_relay">--</span></p>
      <p id="val_alarm" style="display:none; color:#c0392b; font-weight:bold;"></p>
    </div>
  </div>

  <div id="schedule" class="content">
    <div class="card">
      <h2>Programmazione Settimanale (slot da 30 minuti)</h2>
      <p>Clicca per attivare/disattivare (Rosso = Comfort / Acceso)</p>
      <div class="schedule-wrap">
        <div id="grid_container" class="schedule-grid"></div>
      </div>
      <button onclick="saveSchedule()">Salva Programmazione</button>
    </div>
  </div>

  <div id="impegni" class="content">
    <div class="card">
      <h2>Nuovo impegno</h2>
      <label>Data:</label> <input type="date" id="imp_date">
      <label>Testo:</label> <input type="text" id="imp_text" maxlength="100" placeholder="es. Manutenzione caldaia">
      <button onclick="addImpegno()">Aggiungi</button>
      <div id="imp_status"></div>
    </div>
    <div class="card">
      <h2>Impegni salvati</h2>
      <p>Compaiono anche sul display, nella pagina Impegni (max 40).</p>
      <div id="imp_list">Caricamento...</div>
    </div>
  </div>

  <div id="setup" class="content">
    <div class="card">
      <h2>InfluxDB Config</h2>
      <label>Server URL:</label> <input type="text" id="inf_url">
      <label>Organization:</label> <input type="text" id="inf_org">
      <label>Bucket:</label> <input type="text" id="inf_bucket">
      <label>Token:</label> <input type="password" id="inf_token">
    </div>
    <div class="card">
      <h2>API & Calibrazione</h2>
      <label>Meteo API URL:</label> <input type="text" id="weather_url">
      <label>OpenWeather API Key:</label> <input type="text" id="api_key">
      <label>Temp Offset:</label> <input type="number" step="0.1" id="temp_offset">
      <button onclick="saveConfig()">Salva Configurazione</button>
    </div>
    <div class="card">
      <h2>Aggiornamento Firmware OTA</h2>
      <p>Hostname locale: <b>cronoj.local</b></p>
      <label>OTA User:</label> <input type="text" id="ota_user" placeholder="admin">
      <label>OTA Password:</label> <input type="password" id="ota_pass" placeholder="password OTA">
      <input type="file" id="ota_file" accept=".bin,application/octet-stream">
      <button onclick="uploadFirmware()">Carica Firmware</button>
      <progress id="ota_progress" value="0" max="100"></progress>
      <div id="ota_status">Inserisci credenziali OTA, seleziona il file .bin e avvia il caricamento.</div>
    </div>
  </div>

<script>
  const DAY_NAMES = ["Lun", "Mar", "Mer", "Gio", "Ven", "Sab", "Dom"];
  const SLOT_COUNT = 48;
  let scheduleData = Array.from({ length: 7 }, () => Array(SLOT_COUNT).fill(false));

  function openTab(id, tabEl) {
    document.querySelectorAll('.content').forEach(el => el.classList.remove('active'));
    document.querySelectorAll('.tab').forEach(el => el.classList.remove('active'));
    document.getElementById(id).classList.add('active');
    tabEl.classList.add('active');
  }

  function slotLabel(slotIndex) {
    const h = String(Math.floor(slotIndex / 2)).padStart(2, '0');
    const m = slotIndex % 2 === 0 ? '00' : '30';
    return `${h}:${m}`;
  }

  function setCellVisual(cell, isOn) {
    cell.classList.remove('mode-heat', 'mode-off');
    cell.classList.add(isOn ? 'mode-heat' : 'mode-off');
  }

  function initGrid() {
    const grid = document.getElementById('grid_container');
    grid.innerHTML = "";

    const blank = document.createElement('div');
    blank.className = 'sched-cell sched-header';
    blank.innerText = 'Giorno';
    grid.appendChild(blank);

    for (let s = 0; s < SLOT_COUNT; s++) {
      const h = document.createElement('div');
      h.className = 'sched-cell sched-header';
      h.innerText = slotLabel(s);
      grid.appendChild(h);
    }

    for (let d = 0; d < 7; d++) {
      const day = document.createElement('div');
      day.className = 'sched-day';
      day.innerText = DAY_NAMES[d];
      grid.appendChild(day);

      for (let s = 0; s < SLOT_COUNT; s++) {
        const c = document.createElement('div');
        c.className = 'sched-cell mode-off';
        c.dataset.day = d;
        c.dataset.slot = s;
        c.title = `${DAY_NAMES[d]} ${slotLabel(s)}`;
        c.onclick = function() {
          const dayIdx = Number(this.dataset.day);
          const slotIdx = Number(this.dataset.slot);
          scheduleData[dayIdx][slotIdx] = !scheduleData[dayIdx][slotIdx];
          setCellVisual(this, scheduleData[dayIdx][slotIdx]);
        };
        grid.appendChild(c);
      }
    }
  }

  function renderSchedule() {
    document.querySelectorAll('.sched-cell[data-day]').forEach(cell => {
      const d = Number(cell.dataset.day);
      const s = Number(cell.dataset.slot);
      setCellVisual(cell, !!scheduleData[d][s]);
    });
  }

  function unpackDayMask(dayMask) {
    const row = Array(SLOT_COUNT).fill(false);
    let mask = BigInt(dayMask.toString());
    for (let s = 0; s < SLOT_COUNT; s++) {
      row[s] = ((mask >> BigInt(s)) & 1n) === 1n;
    }
    return row;
  }

  function packDayMask(row) {
    let mask = 0n;
    for (let s = 0; s < SLOT_COUNT; s++) {
      if (row[s]) mask |= (1n << BigInt(s));
    }
    return mask.toString();
  }

  function formatOneDecimal(v) {
    if (v === null || v === undefined) return "--";
    const n = Number(v);
    return Number.isFinite(n) ? n.toFixed(1) : "--";
  }

  function fetchStatus() {
    fetch('/api/status').then(r => r.json()).then(d => {
      document.getElementById('val_temp').innerText = formatOneDecimal(d.temp);
      document.getElementById('val_target').innerText = formatOneDecimal(d.target);
      document.getElementById('val_hum').innerText = formatOneDecimal(d.hum);
      document.getElementById('val_press').innerText = formatOneDecimal(d.press);
      document.getElementById('val_relay').innerText = d.relay ? "ON" : "OFF";
      const alarm = document.getElementById('val_alarm');
      let msg = "";
      if (d.sensor_ok === false) msg = "Errore sensori: riscaldamento spento";
      else if (d.safety_lockout) msg = "Pausa di sicurezza (acceso troppo a lungo): ancora " + d.safety_lockout_min + " min";
      alarm.innerText = msg;
      alarm.style.display = msg ? "block" : "none";
    });
  }

  function fetchConfig() {
    fetch('/api/config').then(r => r.json()).then(d => {
      document.getElementById('inf_url').value = d.influxUrl || "";
      document.getElementById('inf_org').value = d.influxOrg || "";
      document.getElementById('inf_bucket').value = d.influxBucket || "";
      document.getElementById('inf_token').value = d.influxToken || "";
      document.getElementById('weather_url').value = d.weatherApiUrl || "";
      document.getElementById('api_key').value = d.weatherKey || "";
      document.getElementById('temp_offset').value = d.tempOffset || 0;
    });
  }

  function fetchSched() {
    fetch('/api/schedule').then(r => r.json()).then(d => {
      const src = Array.isArray(d.schedule) ? d.schedule : [];
      for (let day = 0; day < 7; day++) {
        scheduleData[day] = unpackDayMask(src[day] || "0");
      }
      renderSchedule();
    });
  }

  function saveConfig() {
    const payload = {
      influxUrl: document.getElementById('inf_url').value,
      influxOrg: document.getElementById('inf_org').value,
      influxBucket: document.getElementById('inf_bucket').value,
      influxToken: document.getElementById('inf_token').value,
      weatherApiUrl: document.getElementById('weather_url').value,
      weatherKey: document.getElementById('api_key').value,
      tempOffset: parseFloat(document.getElementById('temp_offset').value || "0")
    };
    fetch('/api/config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload)
    }).then(r => {
      if (r.ok) alert("Configurazione salvata. Riavvio in corso...");
      else alert("Errore salvataggio configurazione");
    });
  }

  function saveSchedule() {
    const payload = { schedule: scheduleData.map(packDayMask) };
    fetch('/api/schedule', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload)
    }).then(r => {
      if (r.ok) alert("Programmazione salvata");
      else alert("Errore salvataggio programmazione");
    });
  }

  function uploadFirmware() {
    const fileInput = document.getElementById('ota_file');
    const progress = document.getElementById('ota_progress');
    const status = document.getElementById('ota_status');
    const otaUser = document.getElementById('ota_user').value.trim();
    const otaPass = document.getElementById('ota_pass').value;
    if (!fileInput.files || fileInput.files.length === 0) {
      status.innerText = "Seleziona prima un firmware .bin";
      return;
    }
    if (!otaUser || !otaPass) {
      status.innerText = "Inserisci OTA user e password";
      return;
    }

    const file = fileInput.files[0];
    const formData = new FormData();
    formData.append('firmware', file, file.name);

    progress.value = 0;
    status.innerText = "Upload in corso...";

    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/ota', true);
    xhr.setRequestHeader('Authorization', 'Basic ' + btoa(otaUser + ":" + otaPass));
    xhr.upload.onprogress = function(e) {
      if (!e.lengthComputable) return;
      progress.value = Math.round((e.loaded / e.total) * 100);
    };
    xhr.onload = function() {
      if (xhr.status === 200) {
        progress.value = 100;
        status.innerText = "OTA completato. Riavvio dispositivo...";
      } else if (xhr.status === 401) {
        status.innerText = "Credenziali OTA non valide";
      } else {
        status.innerText = "Errore OTA: " + xhr.responseText;
      }
    };
    xhr.onerror = function() {
      status.innerText = "Errore rete durante upload OTA";
    };
    xhr.send(formData);
  }

  const MESI = ["gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic"];

  function localIsoDate(d) {
    return d.getFullYear() + "-" + String(d.getMonth() + 1).padStart(2, '0') + "-" + String(d.getDate()).padStart(2, '0');
  }

  function fmtImpDate(iso) {
    const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(iso || "");
    if (!m) return iso || "-";
    return Number(m[3]) + " " + MESI[Number(m[2]) - 1] + " " + m[1];
  }

  // Testi inseriti con textContent: mai interpretati come HTML.
  function fetchImpegni() {
    const box = document.getElementById('imp_list');
    fetch('/api/impegni').then(r => {
      if (!r.ok) throw new Error();
      return r.json();
    }).then(list => {
      box.innerHTML = "";
      if (!Array.isArray(list) || list.length === 0) {
        box.innerText = "Nessun impegno salvato.";
        return;
      }
      const today = localIsoDate(new Date());
      list.sort((a, b) => (a.date || "").localeCompare(b.date || ""));
      list.forEach(it => {
        const row = document.createElement('div');
        row.className = 'imp-row' + (it.date && it.date < today ? ' past' : '');
        const d = document.createElement('span');
        d.className = 'imp-date';
        d.textContent = fmtImpDate(it.date);
        const t = document.createElement('span');
        t.className = 'imp-text';
        t.textContent = it.text || "";
        const del = document.createElement('button');
        del.className = 'del';
        del.textContent = "Elimina";
        del.onclick = () => delImpegno(it.id, it.text);
        row.append(d, t, del);
        box.appendChild(row);
      });
    }).catch(() => { box.innerText = "Errore nel caricamento degli impegni."; });
  }

  function addImpegno() {
    const status = document.getElementById('imp_status');
    const date = document.getElementById('imp_date').value;
    const textEl = document.getElementById('imp_text');
    const text = textEl.value.trim();
    if (!date || !text) {
      status.innerText = "Inserisci data e testo.";
      return;
    }
    status.innerText = "Salvataggio...";
    fetch('/api/impegni', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ date: date, text: text })
    }).then(r => r.text().then(msg => {
      if (r.ok) {
        textEl.value = "";
        status.innerText = "Impegno aggiunto.";
        fetchImpegni();
      } else {
        status.innerText = "Errore: " + msg;
      }
    })).catch(() => { status.innerText = "Errore di rete."; });
  }

  function delImpegno(id, text) {
    if (!confirm("Eliminare l'impegno \"" + (text || "") + "\"?")) return;
    fetch('/api/impegni?id=' + encodeURIComponent(id), { method: 'DELETE' })
      .then(r => { if (r.ok) fetchImpegni(); else alert("Eliminazione non riuscita"); })
      .catch(() => alert("Errore di rete"));
  }

  document.getElementById('imp_date').value = localIsoDate(new Date());

  initGrid();
  fetchStatus();
  fetchConfig();
  fetchSched();
  fetchImpegni();
  setInterval(fetchStatus, 5000);
</script>
</body></html>
)rawliteral";

// Corpo JSON delle POST: arriva a pezzi e si raccoglie in un buffer allocato con
// malloc, perche' la libreria libera _tempObject con free() se la connessione cade.
#define JSON_BODY_MAX 4096

static void collect_json_body(AsyncWebServerRequest *request, uint8_t *data, size_t len,
                              size_t index, size_t total) {
    if (total == 0 || total > JSON_BODY_MAX) return;
    if (index == 0) {
        if (request->_tempObject) free(request->_tempObject);
        request->_tempObject = malloc(total + 1);
    }
    char *buf = reinterpret_cast<char *>(request->_tempObject);
    if (!buf || index + len > total) return;
    memcpy(buf + index, data, len);
    if (index + len == total) buf[total] = '\0';
}

// Restituisce il corpo completo (da liberare con free) o nullptr.
static char *take_json_body(AsyncWebServerRequest *request) {
    char *body = reinterpret_cast<char *>(request->_tempObject);
    request->_tempObject = nullptr;
    return body;
}

static bool parse_slot_mask(JsonVariantConst value, uint64_t &out_mask) {
    if (value.is<const char *>()) {
        const char *s = value.as<const char *>();
        if (!s) return false;
        char *end_ptr = nullptr;
        unsigned long long parsed = strtoull(s, &end_ptr, 10);
        if (end_ptr == s) return false;
        out_mask = static_cast<uint64_t>(parsed);
        return true;
    }
    if (value.is<uint64_t>()) {
        out_mask = value.as<uint64_t>();
        return true;
    }
    if (value.is<unsigned long>()) {
        out_mask = static_cast<uint64_t>(value.as<unsigned long>());
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
//  Impegni: /impegni.json = array di {"id", "date": "AAAA-MM-GG", "text"}
// ---------------------------------------------------------------------------
#define IMPEGNI_FILE        "/impegni.json"
#define IMPEGNI_TMP         "/impegni.tmp"
#define IMPEGNI_MAX         40
#define IMPEGNO_TEXT_MAX    200   // byte UTF-8 (circa 100 caratteri dalla pagina)
#define IMPEGNI_DOC_SIZE    16384
#define IMPEGNI_BODY_MAX    1024

// Carica l'elenco; le voci nel vecchio formato (semplici stringhe) diventano
// oggetti con un id stabile. false se il file esiste ma non e' valido.
static bool impegni_load(DynamicJsonDocument &doc) {
    doc.clear();
    if (LittleFS.exists(IMPEGNI_FILE)) {
        File f = LittleFS.open(IMPEGNI_FILE, "r");
        if (!f) return false;
        DeserializationError err = deserializeJson(doc, f);
        f.close();
        if (err || !doc.is<JsonArray>()) return false;
    } else {
        doc.to<JsonArray>();
    }
    JsonArray arr = doc.as<JsonArray>();
    for (size_t i = 0; i < arr.size(); i++) {
        if (!arr[i].is<const char *>()) continue;
        String text = arr[i].as<const char *>();
        JsonObject o = arr[i].to<JsonObject>();
        o["id"] = String("s") + String((unsigned)i);
        o["date"] = "";
        o["text"] = text;
    }
    return true;
}

// Scrittura su file temporaneo e poi sostituzione: un'interruzione a meta'
// non lascia mai un elenco troncato.
static bool impegni_save(DynamicJsonDocument &doc) {
    File f = LittleFS.open(IMPEGNI_TMP, "w");
    if (!f) return false;
    const size_t written = serializeJson(doc, f);
    f.close();
    if (written == 0) {
        LittleFS.remove(IMPEGNI_TMP);
        return false;
    }
    LittleFS.remove(IMPEGNI_FILE);
    if (!LittleFS.rename(IMPEGNI_TMP, IMPEGNI_FILE)) return false;
    ui_impegni_changed();
    return true;
}

static bool impegno_date_valid(const char *s) {
    if (!s || strlen(s) != 10 || s[4] != '-' || s[7] != '-') return false;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) continue;
        if (s[i] < '0' || s[i] > '9') return false;
    }
    const int y = atoi(s), m = atoi(s + 5), d = atoi(s + 8);
    return y >= 2020 && y <= 2099 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

static bool is_ota_authorized(AsyncWebServerRequest *request) {
    if (OTA_WEB_USERNAME[0] == '\0' || OTA_WEB_PASSWORD[0] == '\0') {
        return true;
    }
    return request->authenticate(OTA_WEB_USERNAME, OTA_WEB_PASSWORD);
}

void setup_web_server() {
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
        request->send(200, "text/html", index_html);
    });

    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest *request) {
        DynamicJsonDocument doc(512);
        auto round1 = [](float v) {
            return std::round(v * 10.0f) / 10.0f;
        };
        const bool sensor_ok = thermo.isSensorOk();
        if (sensor_ok) {
            doc["temp"] = round1(thermo.getCurrentTemp());
            doc["hum"] = round1(thermo.getHumidity());
        } else {
            doc["temp"] = nullptr;
            doc["hum"] = nullptr;
        }
        doc["press"] = round1(thermo.getPressure());
        doc["target"] = round1(thermo.getTarget());
        doc["relay"] = thermo.isHeatingState();
        doc["sensor_ok"] = sensor_ok;
        doc["safety_lockout"] = thermo.isSafetyLockoutActive();
        doc["safety_lockout_min"] = (thermo.getSafetyLockoutRemainingSeconds() + 59) / 60;

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest *request) {
        DynamicJsonDocument doc(1024);
        doc["ssid"] = WiFi.SSID();
        doc["ip"] = WiFi.localIP().toString();
        doc["weatherKey"] = configManager.data.weatherKey;
        doc["weatherApiUrl"] = configManager.data.weatherApiUrl;
        doc["influxUrl"] = configManager.data.influxUrl;
        doc["influxOrg"] = configManager.data.influxOrg;
        doc["influxBucket"] = configManager.data.influxBucket;
        doc["influxToken"] = configManager.data.influxToken;
        doc["tempOffset"] = configManager.data.tempOffset;

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    server.on("/api/schedule", HTTP_GET, [](AsyncWebServerRequest *request) {
        DynamicJsonDocument doc(4096);
        JsonArray sched = doc.createNestedArray("schedule");
        for (int d = 0; d < 7; d++) {
            sched.add(String(configManager.data.weekSchedule[d].timeSlots));
        }
        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    server.on("/api/impegni", HTTP_GET, [](AsyncWebServerRequest *request) {
        DynamicJsonDocument doc(IMPEGNI_DOC_SIZE);
        if (!impegni_load(doc)) {
            request->send(500, "text/plain", "File impegni non valido");
            return;
        }
        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    server.on("/api/impegni", HTTP_DELETE, [](AsyncWebServerRequest *request) {
        if (!request->hasParam("id")) {
            request->send(400, "text/plain", "id mancante");
            return;
        }
        const String id = request->getParam("id")->value();
        DynamicJsonDocument doc(IMPEGNI_DOC_SIZE);
        if (!impegni_load(doc)) {
            request->send(500, "text/plain", "File impegni non valido");
            return;
        }
        JsonArray arr = doc.as<JsonArray>();
        for (size_t i = 0; i < arr.size(); i++) {
            if (id == (arr[i]["id"] | "")) {
                arr.remove(i);
                if (impegni_save(doc)) request->send(200, "text/plain", "Eliminato");
                else request->send(500, "text/plain", "Salvataggio non riuscito");
                return;
            }
        }
        request->send(404, "text/plain", "Impegno non trovato");
    });

    // Il corpo arriva a pezzi in onBody (buffer con malloc: la richiesta lo libera
    // da sola se la connessione cade); onRequest lo elabora a ricezione completata.
    server.on("/api/impegni", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            char *body = reinterpret_cast<char *>(request->_tempObject);
            if (!body) {
                request->send(400, "text/plain", "Richiesta vuota o troppo lunga");
                return;
            }
            // const char*: ArduinoJson copia le stringhe nel documento (con char*
            // punterebbe dentro il buffer, liberato subito dopo).
            StaticJsonDocument<768> in;
            DeserializationError err = deserializeJson(in, static_cast<const char *>(body));
            free(body);
            request->_tempObject = nullptr;
            if (err) {
                request->send(400, "text/plain", "JSON non valido");
                return;
            }

            const char *date = in["date"] | "";
            String text = in["text"] | "";
            text.replace("\r", " ");
            text.replace("\n", " ");
            text.replace("\t", " ");
            text.trim();
            if (!impegno_date_valid(date)) {
                request->send(400, "text/plain", "Data non valida (AAAA-MM-GG)");
                return;
            }
            if (text.length() == 0 || text.length() > IMPEGNO_TEXT_MAX) {
                request->send(400, "text/plain", "Testo vuoto o troppo lungo");
                return;
            }

            DynamicJsonDocument doc(IMPEGNI_DOC_SIZE);
            if (!impegni_load(doc)) {
                request->send(500, "text/plain", "File impegni non valido");
                return;
            }
            JsonArray arr = doc.as<JsonArray>();
            if (arr.size() >= IMPEGNI_MAX) {
                request->send(400, "text/plain", "Troppi impegni: eliminane qualcuno (max 40)");
                return;
            }
            char id[40];
            snprintf(id, sizeof(id), "%s_%lu_%05u", date, (unsigned long)time(NULL),
                     (unsigned)(esp_random() % 100000U));
            JsonObject o = arr.createNestedObject();
            o["id"] = id;
            o["date"] = date;
            o["text"] = text;
            if (doc.overflowed()) {
                request->send(500, "text/plain", "Memoria insufficiente");
                return;
            }
            if (impegni_save(doc)) request->send(200, "text/plain", "Aggiunto");
            else request->send(500, "text/plain", "Salvataggio non riuscito");
        },
        nullptr,
        [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            if (total == 0 || total > IMPEGNI_BODY_MAX) return;
            if (index == 0) {
                if (request->_tempObject) free(request->_tempObject);
                request->_tempObject = malloc(total + 1);
            }
            char *buf = reinterpret_cast<char *>(request->_tempObject);
            if (!buf || index + len > total) return;
            memcpy(buf + index, data, len);
            if (index + len == total) buf[total] = '\0';
        }
    );

    server.on("/api/ota", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            if (!is_ota_authorized(request)) {
                request->requestAuthentication();
                return;
            }
            if (Update.hasError()) {
                request->send(500, "text/plain", "OTA failed");
                return;
            }
            restart_pending = true;
            restart_at_ms = millis() + 1200;
            request->send(200, "text/plain", "OTA OK, rebooting");
        },
        [](AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final) {
            if (!is_ota_authorized(request)) {
                return;
            }
            if (index == 0) {
                Serial.printf("OTA upload start: %s\n", filename.c_str());
                if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
                    Update.printError(Serial);
                }
            }

            if (len > 0) {
                if (Update.write(data, len) != len) {
                    Update.printError(Serial);
                }
            }

            if (final) {
                if (Update.end(true)) {
                    Serial.printf("OTA upload success: %u bytes\n", (unsigned)(index + len));
                } else {
                    Update.printError(Serial);
                }
            }
        }
    );

    // POST con corpo JSON: ogni percorso ha il suo gestore (come /api/impegni).
    // Senza un gestore registrato la libreria, a fine richiesta, risponde da sola
    // 500 e copre la risposta gia' preparata: era l'errore al salvataggio.
    server.on("/api/config", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            char *body = take_json_body(request);
            if (!body) {
                request->send(400, "text/plain", "Richiesta vuota o troppo lunga");
                return;
            }
            StaticJsonDocument<1024> doc;
            DeserializationError error = deserializeJson(doc, static_cast<const char *>(body));
            free(body);
            if (error) {
                request->send(400, "text/plain", "Invalid JSON");
                return;
            }

            strlcpy(configManager.data.weatherKey, doc["weatherKey"] | "", sizeof(configManager.data.weatherKey));
            strlcpy(configManager.data.weatherApiUrl, doc["weatherApiUrl"] | "", sizeof(configManager.data.weatherApiUrl));
            strlcpy(configManager.data.influxUrl, doc["influxUrl"] | "", sizeof(configManager.data.influxUrl));
            strlcpy(configManager.data.influxOrg, doc["influxOrg"] | "", sizeof(configManager.data.influxOrg));
            strlcpy(configManager.data.influxBucket, doc["influxBucket"] | "", sizeof(configManager.data.influxBucket));
            strlcpy(configManager.data.influxToken, doc["influxToken"] | "", sizeof(configManager.data.influxToken));
            configManager.data.tempOffset = doc["tempOffset"] | 0.0f;

            if (configManager.saveConfig()) {
                restart_pending = true;
                restart_at_ms = millis() + 600;
                request->send(200, "text/plain", "OK");
            } else {
                request->send(500, "text/plain", "Save Failed");
            }
        },
        nullptr,
        collect_json_body
    );

    server.on("/api/schedule", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            char *body = take_json_body(request);
            if (!body) {
                request->send(400, "text/plain", "Richiesta vuota o troppo lunga");
                return;
            }
            StaticJsonDocument<2048> doc;
            DeserializationError error = deserializeJson(doc, static_cast<const char *>(body));
            free(body);
            if (error) {
                request->send(400, "text/plain", "Invalid JSON");
                return;
            }

            JsonArray schedule = doc["schedule"].as<JsonArray>();
            if (schedule.isNull() || schedule.size() != 7) {
                request->send(400, "text/plain", "Invalid schedule payload");
                return;
            }

            // Prima si validano tutti i giorni, poi si applica: niente programmi a meta'.
            uint64_t masks[7];
            for (int day = 0; day < 7; day++) {
                if (!parse_slot_mask(schedule[day], masks[day])) {
                    request->send(400, "text/plain", "Invalid schedule value");
                    return;
                }
            }
            for (int day = 0; day < 7; day++) {
                configManager.data.weekSchedule[day].timeSlots = masks[day];
            }

            if (configManager.saveConfig()) {
                request->send(200, "text/plain", "Schedule Saved");
            } else {
                request->send(500, "text/plain", "Save Failed");
            }
        },
        nullptr,
        collect_json_body
    );

    server.begin();
}

void web_interface_loop() {
    if (!restart_pending) return;
    if (millis() < restart_at_ms) return;
    restart_pending = false;
    ESP.restart();
}
