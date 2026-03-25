#include <NimBLEDevice.h>
#include <NimBLEScan.h>
#include <NimBLEUtils.h>
#include <TFT_eSPI.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <InfluxDbClient.h>
#include <WebServer.h>
#include <Preferences.h>
#include "esp_task_wdt.h"

// *** OBJETS ***
TFT_eSPI tft = TFT_eSPI();
TFT_eSprite sprite = TFT_eSprite(&tft);
InfluxDBClient influxClient;
Preferences preferences;
WebServer server(80);

NimBLEClient* pClient = nullptr;
NimBLERemoteCharacteristic* pRemoteChar = nullptr;

static BLEUUID serviceUUID("1826");
static BLEUUID charUUID("2ace");

// *** CONFIGURATION DYNAMIQUE ***
String ssid = "";
String password = "";
String influx_url = "http://192.168.15.251:8086";
String influx_db = "domyos";
String ntfy_server = "https://neutrino.servebeer.com:7202";
String ntfy_topic = "domyos-stats";
String ntfy_token = "";
String bike_mac = "1c:08:c0:46:36:77";

// *** BATTERIE LIPO ***
const int BAT_ADC_PIN = 3;  // Broche de lecture (au milieu du pont)
const int BAT_GND_PIN = 2;  // Broche de masse (en bas du pont)
float batteryVoltage = 0.0;
int batteryPercentage = 0;

// *** ÉTAT BLE ***
bool connected = false;
int xiaomiHR = 0;

// *** DONNÉES SÉANCE ***
float g_speed = 0;
int g_dist = 0;
int g_cadence = 0;
int g_kcal = 0;
int g_hr = 0;
int g_power = 0;

// *** CHRONO ***
unsigned long activeTimeMs = 0;
unsigned long lastUpdateMs = 0;
bool isPedaling = false;

// *** BACKLIGHT ***
const int LB_PIN = 8;
const int LB_PWM_CHAN = 0;
const int LB_PWM_FREQ = 5000;
const int LB_PWM_RES = 8;
int backlight = 128;  // Valeur par défaut (0-255)

// *** WATCHDOG ECRAN ***
unsigned long lastDisplayOk = 0;
const unsigned long DISPLAY_WDT = 10000UL;  // Si pas d'affichage depuis 10s -> reinit

// *** TIMERS & TIMEOUTS ***
const unsigned long HR_TIMEOUT = 20000UL;
const unsigned long INFLUX_INTERVAL = 5000UL;
const unsigned long SESSION_END_TIMEOUT = 20000UL;
const unsigned long BATTERY_INTERVAL = 60000UL;

unsigned long lastHRUpdate = 0;
unsigned long lastInfluxWrite = 0;
unsigned long speedZeroSince = 0;
unsigned long lastBatteryRead = 0;

bool sessionActive = false;
bool sessionEndSent = false;


// =============================================================
// PRÉFÉRENCES
// =============================================================
void loadPreferences() {
  preferences.begin("domyos", false);
  ssid = preferences.getString("ssid", "");
  password = preferences.getString("password", "");
  influx_url = preferences.getString("influx_url", "http://192.168.15.251:8086");
  influx_db = preferences.getString("influx_db", "domyos");
  ntfy_server = preferences.getString("ntfy_server", "https://neutrino.servebeer.com:7202");
  ntfy_topic = preferences.getString("ntfy_topic", "domyos-stats");
  ntfy_token = preferences.getString("ntfy_token", "");
  bike_mac = preferences.getString("bike_mac", "1c:08:c0:46:36:77");
  backlight = preferences.getInt("backlight", 128);
  preferences.end();
}


// =============================================================
// SERVEUR WEB (PORTAIL MAISON)
// =============================================================
void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<title>Configuration Domyos</title>";
  html += "<style>body{font-family: Arial; padding: 20px; background: #222; color: #fff;}";
  html += "input{width: 100%; padding: 8px; margin: 5px 0 15px; box-sizing: border-box; border-radius: 4px; border: 1px solid #555; background: #333; color: white;}";
  html += "input[type=submit]{background: #4CAF50; color: white; border: none; padding: 10px; cursor: pointer; font-weight: bold;}";
  html += "h2{border-bottom: 1px solid #555; padding-bottom: 5px;}</style></head><body>";

  html += "<h1>Configuration Domyos Display     🔋" + String(batteryPercentage) + "% " + String(batteryVoltage) + "V</h1>";
  html += "<form action='/save' method='POST'>";

  html += "<h2>WiFi</h2>";
  html += "SSID: <input type='text' name='ssid' value='" + ssid + "'>";
  html += "Mot de passe: <input type='password' name='password' value='" + password + "'>";

  html += "<h2>InfluxDB</h2>";
  html += "URL: <input type='text' name='influx_url' value='" + influx_url + "'>";
  html += "Base de données: <input type='text' name='influx_db' value='" + influx_db + "'>";

  html += "<h2>Ntfy</h2>";
  html += "Serveur: <input type='text' name='ntfy_server' value='" + ntfy_server + "'>";
  html += "Topic: <input type='text' name='ntfy_topic' value='" + ntfy_topic + "'>";
  html += "Token (optionnel): <input type='text' name='ntfy_token' value='" + ntfy_token + "'>";

  html += "<h2>Vélo</h2>";
  html += "Adresse MAC (xx:xx:xx:xx:xx:xx): <input type='text' name='bike_mac' value='" + bike_mac + "'>";

  html += "<h2>Écran</h2>";
  html += "Luminosité rétroéclairage (0-255):<br>";
  html += "<input type='range' name='backlight' min='0' max='255' value='" + String(backlight) + "' oninput='this.nextElementSibling.value=this.value'>";
  html += "<output>" + String(backlight) + "</output>";

  html += "<input type='submit' value='Sauvegarder et Redémarrer'>";
  html += "</form></body></html>";

  server.send(200, "text/html", html);
}

void handleSave() {
  preferences.begin("domyos", false);
  preferences.putString("ssid", server.arg("ssid"));
  preferences.putString("password", server.arg("password"));
  preferences.putString("influx_url", server.arg("influx_url"));
  preferences.putString("influx_db", server.arg("influx_db"));
  preferences.putString("ntfy_server", server.arg("ntfy_server"));
  preferences.putString("ntfy_topic", server.arg("ntfy_topic"));
  preferences.putString("ntfy_token", server.arg("ntfy_token"));
  preferences.putString("bike_mac", server.arg("bike_mac"));
  preferences.putInt("backlight", server.arg("backlight").toInt());
  preferences.end();

  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'><title>Sauvegarde</title></head><body style='background:#222;color:#fff;font-family:Arial;text-align:center;padding:50px;'>";
  html += "<h2>Configuration sauvegardée !</h2><p>L'ESP32 redémarre...</p></body></html>";
  server.send(200, "text/html", html);

  delay(2000);
  ESP.restart();
}


// =============================================================
// GESTION RÉSEAU & SERVEUR
// =============================================================
void setupNetwork() {

  sprite.fillSprite(TFT_BLACK);
  sprite.setTextColor(TFT_WHITE, TFT_BLACK);
  sprite.setTextDatum(MC_DATUM);
  sprite.drawString("Connexion WiFi...", 64, 80, 2);
  sprite.pushSprite(0, 0);

  WiFi.mode(WIFI_STA);

  if (ssid != "") {
    Serial.println("[WIFI] Tentative connexion à " + ssid);
    WiFi.begin(ssid.c_str(), password.c_str());

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 25) {
      delay(200);
      Serial.print(".");
      attempts++;
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WIFI] Connecté ! IP: " + WiFi.localIP().toString());
    WiFi.setSleep(true);
  } else {
    Serial.println("\n[WIFI] Echec. Lancement Access Point !");
    WiFi.mode(WIFI_AP);
    WiFi.softAP("Domyos-Config");

    sprite.fillSprite(TFT_BLACK);
    sprite.drawString("AP: Domyos-Config", 64, 70, 2);
    sprite.drawString("IP: 192.168.4.1", 64, 90, 2);
    sprite.pushSprite(0, 0);
    delay(4000);  // Laisse le temps de lire
  }

  // Démarrage du serveur web
  server.on("/", handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.begin();
  Serial.println("[WEB] Serveur actif.");
}

void readBatteryLevel() {
  // 1. Allumer le pont diviseur (mettre le GPIO 8 à la masse)
  pinMode(BAT_GND_PIN, OUTPUT);
  digitalWrite(BAT_GND_PIN, LOW);
  delay(100);  // Petit délai pour laisser la tension se stabiliser

  // 2. Lire la tension (en millivolts) via la fonction calibrée de l'ESP32
  //int mv = analogReadMilliVolts(BAT_ADC_PIN);
  // Moyennage sur 16 lectures
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += analogReadMilliVolts(BAT_ADC_PIN);
    delay(2);
  }
  int mv = sum / 16;

  // 3. Eteindre le pont diviseur (remettre le GPIO en haute impédance) pour stoper la fuite
  pinMode(BAT_GND_PIN, INPUT);

  // 4. Calcul (x2 car le pont diviseur 100k/100k divise par 2)
  batteryVoltage = (mv * 2.15) / 1000.0;

  // 5. Calcul du pourcentage estimé (LiPo de 3.2V vide à 4.2V pleine)
  if (batteryVoltage >= 4.2) batteryPercentage = 100;
  else if (batteryVoltage <= 3.2) batteryPercentage = 0;
  else batteryPercentage = (batteryVoltage - 3.2) * 100.0;

  Serial.printf("[BATTERIE] %.2f V (%d %%)\n", batteryVoltage, batteryPercentage);

  // Met à jour l'écran avec la nouvelle valeur
  updateDisplay();
}

// =============================================================
// AFFICHAGE
// =============================================================
void drawHeart(int x, int y, uint16_t color) {
  sprite.fillCircle(x - 2, y, 2, color);
  sprite.fillCircle(x + 2, y, 2, color);
  sprite.fillTriangle(x - 4, y + 1, x + 4, y + 1, x, y + 5, color);
}

void drawBackground() {
  sprite.fillSprite(TFT_BLACK);
  sprite.drawFastHLine(0, 55, 128, 0x39E7);
  sprite.drawFastVLine(64, 55, 105, 0x39E7);
  sprite.setTextDatum(TL_DATUM);
  sprite.setTextColor(TFT_SILVER, TFT_BLACK);
  sprite.drawString("DIST", 5, 60, 1);
  sprite.drawString("FOULEES", 69, 60, 1);
  sprite.drawString("KCAL", 5, 105, 1);
  drawHeart(75, 107, TFT_SILVER);
}

void updateDisplay() {
  drawBackground();

  // CHRONO en grand
  char timeStr[10];
  sprintf(timeStr, "%02d:%02d", (int)(activeTimeMs / 60000), (int)((activeTimeMs / 1000) % 60));
  sprite.setTextColor(TFT_YELLOW, TFT_BLACK);
  sprite.setTextDatum(TC_DATUM);
  sprite.drawString(timeStr, 64, 5, 6);

  // Données secondaires
  sprite.setTextColor(TFT_WHITE, TFT_BLACK);
  sprite.setTextDatum(TL_DATUM);
  sprite.drawNumber(g_dist, 5, 75, 4);
  sprite.drawNumber(g_cadence, 69, 75, 4);
  sprite.drawNumber(g_kcal, 5, 120, 4);

  // HR coloré selon zone
  if (g_hr > 30 && g_hr < 250) {
    uint16_t c = TFT_WHITE;
    if (g_hr > 160) c = TFT_RED;
    else if (g_hr > 140) c = TFT_ORANGE;
    else if (g_hr > 120) c = TFT_GREEN;
    sprite.setTextColor(c, TFT_BLACK);
    sprite.drawNumber(g_hr, 69, 120, 4);
  } else {
    sprite.setTextColor(TFT_DARKGREY, TFT_BLACK);
    sprite.drawString("--", 69, 120, 4);
  }

  // ==========================================
  // BARRE DES TÂCHES (Bas de l'écran Y=150)
  // ==========================================
  uint16_t statusColor = connected ? TFT_DARKGREEN : TFT_MAROON;
  sprite.fillRect(0, 150, 128, 10, statusColor);

  // 1. État BLE (Au centre)
  sprite.setTextDatum(MC_DATUM);
  sprite.setTextColor(TFT_WHITE, statusColor);
  sprite.drawString(connected ? "CONNECTE" : "RECHERCHE", 74, 155, 1);

  // 2. Jauge WiFi (À droite)
  if (WiFi.getMode() == WIFI_STA && WiFi.status() == WL_CONNECTED) {
    int rssi = WiFi.RSSI();
    int bars = 1;
    if (rssi > -70) bars = 3;
    else if (rssi > -85) bars = 2;

    int bx = 115;
    int by = 158;
    sprite.fillRect(bx, by - 2, 2, 2, (bars >= 1) ? TFT_CYAN : statusColor);
    sprite.fillRect(bx + 3, by - 4, 2, 4, (bars >= 2) ? TFT_CYAN : statusColor);
    sprite.fillRect(bx + 6, by - 6, 2, 6, (bars >= 3) ? TFT_CYAN : statusColor);
  }

  // 3. Batterie (À gauche)
  // Si la tension est > 4.5V, l'ESP32 est alimenté par USB : on affiche l'éclair
  bool onUSB = (batteryVoltage > 4.3);

  // Corps de la pile
  sprite.drawRect(2, 152, 14, 6, TFT_WHITE);
  // Bouton de la pile
  sprite.fillRect(16, 154, 2, 2, TFT_WHITE);

  if (onUSB) {
    // Mode USB : Pile pleine + éclair jaune par-dessus
    sprite.fillRect(3, 153, 12, 4, TFT_GREEN);

    // Éclair ⚡ dessiné pixel par pixel au centre de la pile (autour de x=9, y=155)
    // Branche haute gauche -> pointe basse -> branche basse droite
    sprite.drawLine(24, 152, 22, 155, TFT_YELLOW);  // Branche gauche vers pointe
    sprite.drawLine(22, 155, 25, 155, TFT_YELLOW);  // Barre horizontale du milieu
    sprite.drawLine(25, 155, 23, 158, TFT_YELLOW);  // Pointe vers bas droite
  } else {
    // Mode Batterie normal
    int batWidth = (batteryPercentage * 12) / 100;
    uint16_t batColor = TFT_GREEN;
    if (batteryPercentage <= 20) batColor = TFT_RED;
    else if (batteryPercentage <= 50) batColor = TFT_ORANGE;

    if (batWidth > 0) {
      sprite.fillRect(3, 153, batWidth, 4, batColor);
    }

    // Pourcentage uniquement en mode batterie
    sprite.setTextDatum(ML_DATUM);
    sprite.setTextColor(TFT_WHITE, statusColor);
    sprite.drawString(String(batteryPercentage) + "%", 20, 155, 1);
  }
  // ==========================================
  lastDisplayOk = millis();
  sprite.pushSprite(0, 0);
}

// =============================================================
// INFLUXDB & NTFY
// =============================================================
void sendToInflux() {
  if (WiFi.status() != WL_CONNECTED || influx_url.length() < 7) return;

  Point pt("cycling");
  pt.addTag("device", "s3-sport-display");
  pt.addField("speed", g_speed);
  pt.addField("cadence", g_cadence);
  pt.addField("dist", g_dist);
  pt.addField("kcal", g_kcal);
  pt.addField("hr", g_hr);
  pt.addField("battery", batteryPercentage);  // On ajoute la batterie aux stats
  pt.addField("elapsed_s", (long)(activeTimeMs / 1000));
  if (!influxClient.writePoint(pt))
    Serial.println("[InfluxDB] Erreur: " + influxClient.getLastErrorMessage());
}

void restoreChronoFromInflux() {
    if (WiFi.status() != WL_CONNECTED || influx_url.length() < 7) return;

    String url = influx_url + "/query?db=" + influx_db
               + "&q=SELECT+last(\"elapsed_s\")+FROM+\"cycling\""
               + "+WHERE+time+>+now()+-+12h"
               + "+AND+\"device\"='s3-sport-display'";

    HTTPClient http;
    http.begin(url);
    int code = http.GET();
    Serial.printf("[CHRONO] HTTP %d\n", code);

    if (code == 200) {
        String body = http.getString();
        Serial.println("[CHRONO] Réponse: " + body);

        // JSON reçu : {"results":[{"series":[{"values":[[timestamp, 1234]]}]}]}
        // La valeur elapsed_s est le dernier token avant le "]"
        int idx = body.lastIndexOf(",");
        int end = body.indexOf("]", idx);
        if (idx > 0 && end > idx) {
            String valStr = body.substring(idx + 1, end);
            valStr.trim();
            long lastElapsed = valStr.toInt();
            if (lastElapsed > 0) {
                activeTimeMs = (unsigned long)lastElapsed * 1000UL;
                Serial.printf("[CHRONO] Reprise: %ld s\n", lastElapsed);
            } else {
                Serial.println("[CHRONO] Valeur nulle, démarrage à 0");
                activeTimeMs = 0;
            }
        }
    } else {
        Serial.println("[CHRONO] Echec requête, démarrage à 0");
        activeTimeMs = 0;
    }
    http.end();
}



void sendStatsToNtfy() {
  if (WiFi.status() != WL_CONNECTED || ntfy_server.length() < 7) return;

  int totalSec = activeTimeMs / 1000;
  char elapsed[10];
  sprintf(elapsed, "%02d:%02d", totalSec / 60, totalSec % 60);

  String message = "📏 Distance: " + String(g_dist) + " m\n"
                   + "🔥 Calories: " + String(g_kcal) + " kcal\n"
                   + "❤️ FC: " + String(g_hr) + " bpm\n"
                   + "🔋 Batterie: " + String(batteryPercentage) + " %\n"
                   + "⏱️ Durée: " + String(elapsed);

  HTTPClient http;
  http.begin(ntfy_server + "/" + ntfy_topic);
  http.addHeader("Content-Type", "text/plain; charset=utf-8");
  http.addHeader("Title", "Séance Domyos terminée");
  http.addHeader("Priority", "default");
  http.addHeader("Tags", "bicyclist,chart_with_upwards_trend");
  if (ntfy_token.length() > 0)
    http.addHeader("Authorization", "Bearer " + ntfy_token);

  int code = http.POST(message);
  Serial.printf("[ntfy] HTTP %d\n", code);
  http.end();
}

// =============================================================
// CALLBACK BLE FTMS
// =============================================================
void notifyCallback(NimBLERemoteCharacteristic* pBLERemoteCharacteristic, uint8_t* pData, size_t length, bool isNotify) {
  if (length < 3) return;

  uint32_t flags = pData[0] | (pData[1] << 8) | (pData[2] << 16);
  int offset = 3;

  if (offset + 2 <= (int)length) {
    uint16_t speedRaw = pData[offset] | (pData[offset + 1] << 8);
    g_speed = speedRaw / 100.0;
    offset += 2;

    unsigned long now = millis();
    if (g_speed > 0) {
      if (!isPedaling) {
        isPedaling = true;
        lastUpdateMs = now;
      } else {
        activeTimeMs += (now - lastUpdateMs);
        lastUpdateMs = now;
      }
    } else {
      isPedaling = false;
    }
  }

  if ((flags >> 1) & 1) offset += 2;
  if ((flags >> 2) & 1 && offset + 3 <= (int)length) {
    g_dist = pData[offset] | (pData[offset + 1] << 8) | (pData[offset + 2] << 16);
    offset += 3;
  }
  if ((flags >> 3) & 1 && offset + 2 <= (int)length) {
    g_cadence = pData[offset] | (pData[offset + 1] << 8);
    offset += 2;
  }
  if ((flags >> 4) & 1) offset += 2;
  if ((flags >> 6) & 1 && offset + 2 <= (int)length) {
    g_power = pData[offset] | (pData[offset + 1] << 8);
    offset += 2;
  }
  if ((flags >> 10) & 1 && offset + 5 <= (int)length) {
    g_kcal = pData[offset + 2] | (pData[offset + 3] << 8);
    offset += 5;
  }
  
  g_hr = (millis() - lastHRUpdate < HR_TIMEOUT) ? xiaomiHR : 0;
  updateDisplay();
}

// =============================================================
// SETUP
// =============================================================
void setup() {
  // Init Batterie (Sécurité anti-fuite immédiate)
  pinMode(BAT_GND_PIN, INPUT);

  esp_task_wdt_deinit();
  Serial.begin(115200);
  delay(1000);
  loadPreferences();
  tft.init();
  // Démarrage du rétroéclairage avec la valeur sauvegardée
  ledcSetup(LB_PWM_CHAN, LB_PWM_FREQ, LB_PWM_RES);
  ledcAttachPin(LB_PIN, LB_PWM_CHAN);
  ledcWrite(LB_PWM_CHAN, backlight);
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  sprite.createSprite(128, 160);

  // Première lecture forcée de la batterie au démarrage
  readBatteryLevel();

  // 1. Initialisation BLE en premier
  NimBLEDevice::init("S3-Sport-Display");
  pClient = NimBLEDevice::createClient();

  // 2. Initialisation Réseau & Serveur Web Maison
  setupNetwork();

  // 3. Configuration InfluxDB (si valide)
  if (influx_url.length() > 6) {
    influxClient.setConnectionParamsV1(influx_url.c_str(), influx_db.c_str());
     restoreChronoFromInflux();
  }

  // 4. Configuration OTA
  ArduinoOTA.setHostname("S3-Sport-Display");
  ArduinoOTA.begin();

  updateDisplay();
}

// =============================================================
// LOOP
// =============================================================
void loop() {
  ArduinoOTA.handle();

  // Le serveur web ne répond aux requêtes QUE si le vélo est à l'arrêt
  if (g_speed == 0) {
    server.handleClient();
  }

  // Lecture Batterie périodique (toutes les 30s)
  if (millis() - lastBatteryRead >= BATTERY_INTERVAL) {
    lastBatteryRead = millis();
    readBatteryLevel();
  }

  // Garde-fou BLE
  if (pClient == nullptr) {
    pClient = NimBLEDevice::createClient();
    delay(100);
    return;
  }

  // Détection début/fin de séance
  if (g_speed > 0) {
    sessionActive = true;
    sessionEndSent = false;
    speedZeroSince = 0;
  } else if (sessionActive && !sessionEndSent) {
    if (speedZeroSince == 0) speedZeroSince = millis();
    if (millis() - speedZeroSince >= SESSION_END_TIMEOUT) {
      Serial.println("[SESSION] Fin de séance détectée");
      sendToInflux();
      sendStatsToNtfy();

      sessionActive = false;
      sessionEndSent = true;
      activeTimeMs = 0;
      isPedaling = false;
      sendToInflux(); 
    }
  }

  // InfluxDB périodique
  if (sessionActive && millis() - lastInfluxWrite >= INFLUX_INTERVAL) {
    lastInfluxWrite = millis();
    sendToInflux();
  }

  // ======= GESTION BLE =======
  NimBLEScan* pBLEScan = NimBLEDevice::getScan();

  if (!pClient->isConnected()) {
    connected = false;
    updateDisplay();
    delay(10);

    NimBLEScanResults found = pBLEScan->start(1, false);
    NimBLEAdvertisedDevice* dBike = nullptr;

    for (int i = 0; i < found.getCount(); i++) {
      NimBLEAdvertisedDevice d = found.getDevice(i);

      // Comparaison MAC
      std::string targetMac(bike_mac.c_str());

      if (d.getAddress().toString() == targetMac) {
        dBike = pBLEScan->getResults().getDevice(NimBLEAddress(targetMac));
      }

      if (d.haveManufacturerData()) {
        std::string md = d.getManufacturerData();
        if (md.length() >= 6 && md[0] == 0x57 && md[1] == 0x01) {
          int hr = (uint8_t)md[5];
          int rssi = d.getRSSI();
          static int bestRSSI = -999;
          if (hr > 30 && hr < 250 && rssi > bestRSSI) {
            xiaomiHR = hr;
            bestRSSI = rssi;
            lastHRUpdate = millis();
          }
        }
      }
    }

    if (dBike != nullptr) {
      pBLEScan->stop();
      if (pClient->connect(dBike)) {
        NimBLERemoteService* pSvc = pClient->getService(serviceUUID);
        if (pSvc) {
          pRemoteChar = pSvc->getCharacteristic(charUUID);
          if (pRemoteChar && pRemoteChar->canNotify()) {
            //activeTimeMs = 0;
            lastUpdateMs = millis();
            isPedaling = false;
            if (pRemoteChar->subscribe(true, notifyCallback)) {
              connected = true;
              updateDisplay();
            }
          }
        }
      }
    }
    pBLEScan->clearResults();

  } else {
    // Connecté au vélo : scan HR uniquement
    NimBLEScanResults found = pBLEScan->start(1, false);
    int bestRSSI = -999, bestHR = 0;
    for (int i = 0; i < found.getCount(); i++) {
      NimBLEAdvertisedDevice d = found.getDevice(i);
      if (d.haveManufacturerData()) {
        std::string md = d.getManufacturerData();
        if (md.length() >= 6 && md[0] == 0x57 && md[1] == 0x01) {
          int hr = (uint8_t)md[5];
          int rssi = d.getRSSI();
          if (hr > 30 && hr < 250 && rssi > bestRSSI) {
            bestHR = hr;
            bestRSSI = rssi;
          }
        }
      }
    }
    if (bestRSSI > -999) {
      xiaomiHR = bestHR;
      lastHRUpdate = millis();
    }
    pBLEScan->clearResults();
  }
  // Watchdog écran
  if (millis() - lastDisplayOk > DISPLAY_WDT) {
    Serial.println("[DISPLAY] Watchdog: reinit écran !");
    tft.init();
    tft.setRotation(0);
    ledcWrite(LB_PWM_CHAN, backlight);
    lastDisplayOk = millis();
  }
}
