/*
 * ESP8266 Climate Control Panel
 *
 * Hardware: ESP-01 + SHT31-D + 2-Channel Relay Module
 *
 * ESP-01 Wiring:
 *   VCC      → 3.3V
 *   GND      → GND (common with relay & sensor)
 *   CH_PD    → 3.3V (via 10k pull-up)
 *   GPIO0    → SHT31-D SDA (+ 4.7k pull-up to 3.3V)
 *   GPIO2    → SHT31-D SCL (+ 4.7k pull-up to 3.3V)
 *   TX (GPIO1) → Relay IN1
 *   RX (GPIO3) → Relay IN2
 *
 * SHT31-D:
 *   VCC → 3.3V, GND → GND, SDA → GPIO0, SCL → GPIO2
 *
 * 2-Channel Relay:
 *   VCC → 5V (USB adapter or external supply)
 *   GND → common GND
 *   IN1 → TX, IN2 → RX
 *   (Active LOW: IN=LOW → relay ON)
 *
 * Required library: WebSockets by Markus Sattler
 */

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <WebSocketsServer.h>
#include <Wire.h>
#include <EEPROM.h>

// ─── WiFi ────────────────────────────────────────────────────────
const char* ssid     = "X28-2.4G-4EDE6D";
const char* password = "7BDA33F7";

// ─── Pins (ESP-01) ──────────────────────────────────────────────
#define SDA_PIN      0   // GPIO0
#define SCL_PIN      2   // GPIO2
#define RELAY1_PIN   1   // TX (GPIO1) — lose serial after setup
#define RELAY2_PIN   3   // RX (GPIO3)

// ─── SHT31-D ────────────────────────────────────────────────────
#define SHT31_ADDR   0x44

// ─── EEPROM ─────────────────────────────────────────────────────
#define EEPROM_SIZE   16
#define EE_MAGIC      0xA5
#define EE_ADDR_MAGIC 0
#define EE_ADDR_TT    1   // float (4 bytes)
#define EE_ADDR_TH    5   // float (4 bytes)
#define EE_ADDR_AUTO1 9   // uint8_t (1 byte)
#define EE_ADDR_AUTO2 10  // uint8_t (1 byte)

// ─── State ──────────────────────────────────────────────────────
float    temperature = NAN;
float    humidity    = NAN;
bool     relay1      = false;
bool     relay2      = false;
float    triggerTemp = 30.0;
float    triggerHum  = 60.0;
bool     autoMode1   = false;
bool     autoMode2   = false;

unsigned long lastRead    = 0;
unsigned long lastAutoChk = 0;
const unsigned long READ_INTERVAL   = 2000;
const unsigned long AUTO_INTERVAL   = 1000;

// ─── Servers ────────────────────────────────────────────────────
ESP8266WebServer server(80);
WebSocketsServer ws(81);

// ============================================================
// SHT31-D — I2C (manual, no library needed)
// ============================================================
uint8_t crc8(const uint8_t* data, uint8_t len) {
  uint8_t crc = 0xFF;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; b++)
      crc = (crc & 0x80) ? ((crc << 1) ^ 0x31) : (crc << 1);
  }
  return crc;
}

bool readSHT31() {
  Wire.beginTransmission(SHT31_ADDR);
  Wire.write(0x24);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0) return false;

  delay(20);

  if (Wire.requestFrom((uint8_t)SHT31_ADDR, (uint8_t)6) != 6) return false;

  uint8_t d[6];
  for (uint8_t i = 0; i < 6; i++) d[i] = Wire.read();

  if (crc8(d, 2) != d[2]) return false;
  if (crc8(d + 3, 2) != d[5]) return false;

  uint16_t rawT = ((uint16_t)d[0] << 8) | d[1];
  uint16_t rawH = ((uint16_t)d[3] << 8) | d[4];

  temperature = -45.0f + 175.0f * (float)rawT / 65535.0f;
  humidity    = 100.0f  * (float)rawH / 65535.0f;

  return true;
}

// ============================================================
// EEPROM
// ============================================================
void loadSettings() {
  EEPROM.begin(EEPROM_SIZE);
  if (EEPROM.read(EE_ADDR_MAGIC) == EE_MAGIC) {
    EEPROM.get(EE_ADDR_TT, triggerTemp);
    EEPROM.get(EE_ADDR_TH, triggerHum);
    autoMode1 = EEPROM.read(EE_ADDR_AUTO1);
    autoMode2 = EEPROM.read(EE_ADDR_AUTO2);
    if (isnan(triggerTemp) || triggerTemp < -10 || triggerTemp > 60) triggerTemp = 30.0;
    if (isnan(triggerHum)  || triggerHum  < 0   || triggerHum  > 100) triggerHum  = 60.0;
    if (autoMode1 != 0 && autoMode1 != 1) autoMode1 = 0;
    if (autoMode2 != 0 && autoMode2 != 1) autoMode2 = 0;
  }
}

void saveSettings() {
  EEPROM.write(EE_ADDR_MAGIC, EE_MAGIC);
  EEPROM.put(EE_ADDR_TT, triggerTemp);
  EEPROM.put(EE_ADDR_TH, triggerHum);
  EEPROM.write(EE_ADDR_AUTO1, autoMode1 ? 1 : 0);
  EEPROM.write(EE_ADDR_AUTO2, autoMode2 ? 1 : 0);
  EEPROM.commit();
}

// ============================================================
// Relay
// ============================================================
void setRelay(uint8_t r, bool on) {
  if (r == 1) { relay1 = on; digitalWrite(RELAY1_PIN, on ? LOW : HIGH); }
  else        { relay2 = on; digitalWrite(RELAY2_PIN, on ? LOW : HIGH); }
}

// ============================================================
// Broadcast
// ============================================================
void broadcastState() {
  String s;
  s.reserve(180);
  s = "{\"temp\":";
  s += isnan(temperature) ? "null" : String(temperature, 1);
  s += ",\"hum\":";
  s += isnan(humidity) ? "null" : String(humidity, 1);
  s += ",\"r1\":";  s += relay1 ? "1" : "0";
  s += ",\"r2\":";  s += relay2 ? "1" : "0";
  s += ",\"tt\":";  s += String(triggerTemp, 1);
  s += ",\"th\":";  s += String(triggerHum, 1);
  s += ",\"a1\":";  s += autoMode1 ? "1" : "0";
  s += ",\"a2\":";  s += autoMode2 ? "1" : "0";
  s += "}";
  ws.broadcastTXT(s);
}

// ============================================================
// WebSocket handler
// ============================================================
void onWsEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t len) {
  if (type == WStype_CONNECTED) {
    broadcastState();
  } else if (type == WStype_TEXT) {
    payload[len] = 0;
    const char* cmd = (const char*)payload;

    if      (strcmp(cmd, "r1on")  == 0) setRelay(1, true);
    else if (strcmp(cmd, "r1off") == 0) setRelay(1, false);
    else if (strcmp(cmd, "r2on")  == 0) setRelay(2, true);
    else if (strcmp(cmd, "r2off") == 0) setRelay(2, false);
    else if (strcmp(cmd, "a1on") == 0)  { autoMode1 = true;  saveSettings(); }
    else if (strcmp(cmd, "a1off") == 0) { autoMode1 = false; saveSettings(); }
    else if (strcmp(cmd, "a2on") == 0)  { autoMode2 = true;  saveSettings(); }
    else if (strcmp(cmd, "a2off") == 0) { autoMode2 = false; saveSettings(); }
    else if (strncmp(cmd, "tt:", 3) == 0) {
      float v = atof(cmd + 3);
      if (v >= -10 && v <= 60) { triggerTemp = v; saveSettings(); checkAuto(); }
    }
    else if (strncmp(cmd, "th:", 3) == 0) {
      float v = atof(cmd + 3);
      if (v >= 0 && v <= 100) { triggerHum = v; saveSettings(); checkAuto(); }
    }

    broadcastState();
  }
}

// ============================================================
// Auto control — each relay independently follows thresholds
// ============================================================
void checkAuto() {
  if (isnan(temperature) || isnan(humidity)) return;

  if (autoMode1) setRelay(1, temperature > triggerTemp);
  if (autoMode2) setRelay(2, humidity > triggerHum);
}

// ============================================================
// HTML Panel (PROGMEM)
// ============================================================
const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<title>Climate Panel</title>
<style>
*{margin:0;padding:0;box-sizing:border-box}
body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;background:#0a0a0f;color:#e0e0e0;min-height:100vh;display:flex;justify-content:center;padding:20px}
.wrap{width:100%;max-width:440px}
.hdr{text-align:center;padding:16px 0 20px}
.hdr h1{font-size:20px;font-weight:700;letter-spacing:.5px}
.hdr p{font-size:12px;color:#555;margin-top:4px}

/* Sensor cards */
.srow{display:grid;grid-template-columns:1fr 1fr;gap:14px;margin-bottom:18px}
.scard{background:linear-gradient(145deg,#141420,#1a1a2e);border:1px solid #2a2a3e;border-radius:18px;padding:28px 16px;text-align:center;position:relative;overflow:hidden}
.scard::before{content:'';position:absolute;top:-30px;right:-30px;width:80px;height:80px;border-radius:50%;opacity:.07}
.scard.temp::before{background:#ff9800}
.scard.hum::before{background:#29b6f6}
.sval{font-size:44px;font-weight:700;line-height:1;transition:color .4s}
.scard.temp .sval{color:#ff9800}
.scard.hum .sval{color:#29b6f6}
.sunit{font-size:18px;font-weight:400;opacity:.6}
.slabel{font-size:11px;color:#666;text-transform:uppercase;letter-spacing:1.5px;margin-top:10px}

/* Section */
.sec{background:linear-gradient(145deg,#141420,#1a1a2e);border:1px solid #2a2a3e;border-radius:18px;padding:18px 20px;margin-bottom:14px}
.stitle{font-size:11px;color:#555;text-transform:uppercase;letter-spacing:1.5px;margin-bottom:14px}

/* Threshold row */
.trow{display:flex;align-items:center;justify-content:space-between;padding:10px 0;border-bottom:1px solid #1a1a2a}
.trow:last-child{border-bottom:none}
.tlbl{font-size:14px;color:#aaa;flex:1}
.tctrl{display:flex;align-items:center;gap:10px}
.tbtn{width:34px;height:34px;border-radius:10px;border:1px solid #2a2a3e;background:#0f0f1a;color:#888;font-size:18px;cursor:pointer;display:flex;align-items:center;justify-content:center;transition:all .15s;user-select:none}
.tbtn:hover{background:#2a2a3e;color:#fff}
.tbtn:active{transform:scale(.92)}
.tval{font-size:18px;font-weight:600;min-width:65px;text-align:center;color:#e0e0e0}

/* Relay cards */
.rrow{display:grid;grid-template-columns:1fr 1fr;gap:14px}
.rcard{background:#0f0f1a;border:1px solid #2a2a3e;border-radius:14px;padding:18px 14px;text-align:center}
.rname{font-size:13px;font-weight:600;margin-bottom:6px;letter-spacing:.5px}
.rstatus{font-size:11px;padding:3px 10px;border-radius:20px;display:inline-block;margin-bottom:14px;transition:all .3s}
.rstatus.on{background:rgba(0,230,118,.12);color:#00e676}
.rstatus.off{background:rgba(255,255,255,.04);color:#444}
.rbtn{width:100%;padding:12px;border:none;border-radius:10px;font-size:14px;font-weight:600;cursor:pointer;transition:all .2s;letter-spacing:.3px}
.rbtn.on{background:#00c853;color:#000}
.rbtn.on:hover{background:#00e676}
.rbtn.off{background:#1a1a2a;color:#666;border:1px solid #2a2a3e}
.rbtn.off:hover{background:#222;color:#aaa}
.rbtn:active{transform:scale(.96)}

/* Connection */
.conn{text-align:center;padding:14px 0;font-size:11px;color:#444;letter-spacing:.5px}
.conn.ok{color:#00e676}
.conn.err{color:#ff5252}

/* Auto mode toggle */
.auto-row{display:flex;align-items:center;justify-content:space-between;padding:14px 20px;background:linear-gradient(145deg,#141420,#1a1a2e);border:1px solid #2a2a3e;border-radius:18px;margin-bottom:14px}
.auto-lbl{font-size:14px;font-weight:600;color:#aaa}
.auto-sub{font-size:11px;color:#555;margin-top:2px}
.sw{position:relative;width:48px;height:26px;cursor:pointer}
.sw input{opacity:0;width:0;height:0}
.sw .sl{position:absolute;inset:0;background:#2a2a3e;border-radius:13px;transition:.3s}
.sw .sl::before{content:'';position:absolute;height:20px;width:20px;left:3px;bottom:3px;background:#666;border-radius:50%;transition:.3s}
.sw input:checked+.sl{background:#00c853}
.sw input:checked+.sl::before{transform:translateX(22px);background:#fff}

/* Relay auto toggle inside card */
.rauto{display:flex;align-items:center;justify-content:space-between;padding:8px 0;margin-bottom:10px;border-bottom:1px solid #1a1a2a}
.rauto-lbl{font-size:11px;color:#666;text-transform:uppercase;letter-spacing:.5px}

/* Color coding for sensor values */
.val-cold{color:#42a5f5!important}
.val-ok{color:#00e676!important}
.val-warm{color:#ff9800!important}
.val-hot{color:#ff5252!important}
.hum-dry{color:#ff9800!important}
.hum-ok{color:#29b6f6!important}
.hum-wet{color:#5c6bc0!important}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <h1>Climate Control</h1>
    <p>Live sensor data &amp; relay control</p>
  </div>

  <!-- Sensor readings -->
  <div class="srow">
    <div class="scard temp">
      <div class="sval" id="tv">--</div>
      <div class="slabel">Temperature</div>
    </div>
    <div class="scard hum">
      <div class="sval" id="hv">--</div>
      <div class="slabel">Humidity</div>
    </div>
  </div>

  <!-- Thresholds -->
  <div class="sec">
    <div class="stitle">Trigger Thresholds</div>
    <div class="trow">
      <div class="tlbl">Temperature</div>
      <div class="tctrl">
        <div class="tbtn" onclick="adj('tt',-0.5)">&minus;</div>
        <div class="tval" id="ttv">30.0&deg;C</div>
        <div class="tbtn" onclick="adj('tt',0.5)">+</div>
      </div>
    </div>
    <div class="trow">
      <div class="tlbl">Humidity</div>
      <div class="tctrl">
        <div class="tbtn" onclick="adj('th',-1)">&minus;</div>
        <div class="tval" id="thv">60.0%</div>
        <div class="tbtn" onclick="adj('th',1)">+</div>
      </div>
    </div>
  </div>

  <!-- Relays -->
  <div class="sec">
    <div class="stitle">Relays</div>
    <div class="rrow">
      <div class="rcard">
        <div class="rname">Relay 1</div>
        <div class="rauto">
          <span class="rauto-lbl">Auto</span>
          <label class="sw"><input type="checkbox" id="a1sw" onchange="toggleAuto(1)"><span class="sl"></span></label>
        </div>
        <div class="rstatus off" id="rs1">OFF</div>
        <button class="rbtn off" id="rb1" onclick="toggle(1)">OFF</button>
      </div>
      <div class="rcard">
        <div class="rname">Relay 2</div>
        <div class="rauto">
          <span class="rauto-lbl">Auto</span>
          <label class="sw"><input type="checkbox" id="a2sw" onchange="toggleAuto(2)"><span class="sl"></span></label>
        </div>
        <div class="rstatus off" id="rs2">OFF</div>
        <button class="rbtn off" id="rb2" onclick="toggle(2)">OFF</button>
      </div>
    </div>
  </div>

  <div class="conn" id="conn">Connecting...</div>
</div>

<script>
var ws,recon;
var tv=document.getElementById('tv'),hv=document.getElementById('hv');
var ttv=document.getElementById('ttv'),thv=document.getElementById('thv');
var rb1=document.getElementById('rb1'),rb2=document.getElementById('rb2');
var rs1=document.getElementById('rs1'),rs2=document.getElementById('rs2');
var conn=document.getElementById('conn');
var a1sw=document.getElementById('a1sw'),a2sw=document.getElementById('a2sw');

function tempClass(v){if(v===null)return'';if(v<18)return'val-cold';if(v<26)return'val-ok';if(v<32)return'val-warm';return'val-hot'}
function humClass(v){if(v===null)return'';if(v<30)return'hum-dry';if(v<60)return'hum-ok';return'hum-wet'}

function setRelayUI(n,on){
  var b=document.getElementById('rb'+n),s=document.getElementById('rs'+n);
  b.className='rbtn '+(on?'on':'off');
  b.textContent=on?'ON':'OFF';
  s.className='rstatus '+(on?'on':'off');
  s.textContent=on?'ACTIVE':'IDLE';
}

function update(d){
  if(d.temp!==null&&d.temp!==undefined){tv.textContent=d.temp.toFixed(1)+'\u00B0';tv.className='sval '+tempClass(d.temp)}
  if(d.hum!==null&&d.hum!==undefined){hv.textContent=d.hum.toFixed(1)+'%';hv.className='sval '+humClass(d.hum)}
  if(d.tt!==undefined)ttv.innerHTML=d.tt.toFixed(1)+'&deg;C';
  if(d.th!==undefined)thv.textContent=d.th.toFixed(1)+'%';
  if(d.r1!==undefined)setRelayUI(1,d.r1);
  if(d.r2!==undefined)setRelayUI(2,d.r2);
  if(d.a1!==undefined)a1sw.checked=!!d.a1;
  if(d.a2!==undefined)a2sw.checked=!!d.a2;
}

function send(t){if(ws&&ws.readyState===1)ws.send(t)}

function toggle(n){send(n===1?(rb1.classList.contains('on')?'r1off':'r1on'):(rb2.classList.contains('on')?'r2off':'r2on'))}

function toggleAuto(n){var sw=n===1?a1sw:a2sw;send(sw.checked?'a'+n+'on':'a'+n+'off')}

function adj(key,delta){
  var el=key==='tt'?ttv:thv;
  var cur=parseFloat(el.textContent);
  var v=Math.round((cur+delta)*10)/10;
  if(key==='tt'){v=Math.max(-10,Math.min(60,v));el.innerHTML=v.toFixed(1)+'&deg;C';send('tt:'+v.toFixed(1))}
  else{v=Math.max(0,Math.min(100,v));el.textContent=v.toFixed(1)+'%';send('th:'+v.toFixed(1))}
}

function connect(){
  var host=location.hostname;
  ws=new WebSocket('ws://'+host+':81/');
  ws.onopen=function(){clearTimeout(recon);conn.className='conn ok';conn.textContent='Connected';ws.send('?')};
  ws.onmessage=function(e){try{update(JSON.parse(e.data))}catch(x){}};
  ws.onclose=function(){conn.className='conn err';conn.textContent='Disconnected — reconnecting...';recon=setTimeout(connect,2000)};
  ws.onerror=function(){ws.close()};
}
connect();
</script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html", PAGE);
}

// ============================================================
// Setup
// ============================================================
void setup() {
  // Relay pins — set HIGH (OFF) immediately to avoid chatter
  pinMode(RELAY1_PIN, OUTPUT);
  pinMode(RELAY2_PIN, OUTPUT);
  digitalWrite(RELAY1_PIN, HIGH);
  digitalWrite(RELAY2_PIN, HIGH);

  // I2C
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);

  // Load saved thresholds
  loadSettings();

  // WiFi
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(500);

  // Servers
  server.on("/", handleRoot);
  server.begin();

  ws.begin();
  ws.onEvent(onWsEvent);

  // Initial read
  readSHT31();
  broadcastState();
}

// ============================================================
// Loop
// ============================================================
void loop() {
  server.handleClient();
  ws.loop();

  unsigned long now = millis();
  if (now - lastRead >= READ_INTERVAL) {
    lastRead = now;
    readSHT31();
    broadcastState();
  }

  if (now - lastAutoChk >= AUTO_INTERVAL) {
    lastAutoChk = now;
    checkAuto();
  }
}
