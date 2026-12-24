
#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>

// =====================================
// 1. WIFI
// =====================================
const char* ssid = "aaaaaaaaaaaa";
const char* password = "123456789aa";

// =====================================
// 2. MQTT
// =====================================
const char* mqtt_server = "192.168.137.178";
const int mqtt_port = 1883;

const char* water_topic  = "smart_irrigation/water/level";
const char* soil_topic   = "smart_irrigation/soil/moisture";
const char* dht_topic    = "smart_irrigation/dht11";
const char* pump_topic   = "smart_irrigation/pump/status";
const char* mode_topic   = "smart_irrigation/pump/mode";
const char* manual_topic = "smart_irrigation/pump/manual";

WiFiClient espClient;
PubSubClient mqttClient(espClient);

// =====================================
// 3. GPIO
// =====================================
#define WATER_PIN 35
#define SOIL_PIN 34
#define DHT_PIN 13

#define RELAY_PIN 27
#define LED_RED 25
#define LED_GREEN 26

#define DHT_TYPE DHT11
DHT dht(DHT_PIN, DHT_TYPE);

// Relay: HIGH = ON, LOW = OFF
const int RELAY_ON = HIGH;
const int RELAY_OFF = LOW;

// =====================================
// 4. CALIBRATION
// =====================================
const int WATER_EMPTY = 0;
const int WATER_FULL = 1850; // Ajuster selon calibration

const int SOIL_DRY_VALUE = 4095;
const int SOIL_WET_VALUE = 1817;

// =====================================
// 5. THRESHOLDS
// =====================================
const float WATER_MIN = 10.0;

const float SOIL_START = 30.0;
const float SOIL_STOP = 60.0;

const float TEMP_LIMIT = 30.0;

// =====================================
// 6. VARIABLES
// =====================================
String pumpMode = "AUTO";

bool manualPumpRequest = false;
bool pumpState = false;

bool lowWaterAlarm = false;
bool fullWaterIndicator = false;

unsigned long lastPublish = 0;
const unsigned long PUBLISH_INTERVAL = 2000;

// =====================================
// 7. AVERAGE FILTER
// =====================================
const int NB_MESURES = 10;

int lireMoyenne(int pin) {
  long somme = 0;

  for (int i = 0; i < NB_MESURES; i++) {
    somme += analogRead(pin);
    delay(10);
  }

  return somme / NB_MESURES;
}

// =====================================
// 8. WIFI
// =====================================
void connecterWiFi() {

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  Serial.print("Connexion WiFi");

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nWiFi CONNECTE !");
  Serial.print("IP ESP32: ");
  Serial.println(WiFi.localIP());
}

// =====================================
// 9. PUMP CONTROL
// =====================================
void commanderPompe(bool etat) {

  if (pumpState == etat) return;

  pumpState = etat;

  digitalWrite(
    RELAY_PIN,
    pumpState ? RELAY_ON : RELAY_OFF
  );

  Serial.println(
    pumpState ? "POMPE ON" : "POMPE OFF"
  );
}

// =====================================
// 10. LED CONTROL
// =====================================
void gererLEDs(float waterLevel) {

  if (waterLevel <= 5.0) {
    lowWaterAlarm = true;
    fullWaterIndicator = false;
  }
  else if (waterLevel >= 10.0) {
    lowWaterAlarm = false;
  }

  if (waterLevel >= 91.0) {
    fullWaterIndicator = true;
    lowWaterAlarm = false;
  }
  else if (waterLevel <= 90.0) {
    fullWaterIndicator = false;
  }

  digitalWrite(LED_RED, lowWaterAlarm ? HIGH : LOW);
  digitalWrite(LED_GREEN, fullWaterIndicator ? HIGH : LOW);
}

// =====================================
// 11. MQTT CALLBACK
// =====================================
void callback(char* topic, byte* payload, unsigned int length) {

  String message = "";

  for (unsigned int i = 0; i < length; i++) {
    message += (char)payload[i];
  }

  Serial.print("MQTT Topic: ");
  Serial.println(topic);

  Serial.print("Message: ");
  Serial.println(message);

  if (String(topic) == mode_topic) {

    message.trim();
    message.toUpperCase();

    if (message == "AUTO" || message == "MANUEL") {

      pumpMode = message;

      if (pumpMode == "AUTO") {
        manualPumpRequest = false;
      }

      Serial.print("MODE = ");
      Serial.println(pumpMode);
    }
  }

  else if (String(topic) == manual_topic) {

    message.trim();
    message.toUpperCase();

    if (message == "ON") {
      manualPumpRequest = true;
    }
    else if (message == "OFF") {
      manualPumpRequest = false;
    }
  }
}

// =====================================
// 12. MQTT CONNECTION
// =====================================
void reconnectMQTT() {

  while (!mqttClient.connected()) {

    Serial.print("Connexion MQTT...");

    if (mqttClient.connect("ESP32-Irrigation-System")) {

      Serial.println("CONNECTE !");

      mqttClient.subscribe(mode_topic);
      mqttClient.subscribe(manual_topic);

      Serial.println("Subscriptions MQTT OK");

      // Initialisation en mode AUTO
      pumpMode = "AUTO";
      manualPumpRequest = false;
      commanderPompe(false);

    } else {

      Serial.print("Erreur MQTT: ");
      Serial.println(mqttClient.state());

      delay(3000);
    }
  }
}

// =====================================
// 13. PUMP AUTOMATIC / MANUAL
// =====================================
void gererPompe(
  float soilMoisture,
  float waterLevel,
  int waterRaw,
  float temperature,
  bool dhtValid
) {

  // Sécurité: niveau d'eau insuffisant
  if (waterLevel <= WATER_MIN || waterRaw > 3000) {
    commanderPompe(false);
    Serial.println("SECURITE: RESERVOIR VIDE !");
    return;
  }

  // Sécurité: DHT invalide
  if (!dhtValid) {
    commanderPompe(false);
    Serial.println("SECURITE: ERREUR DHT11 !");
    return;
  }

  // Sécurité: température élevée
  if (temperature >= TEMP_LIMIT) {
    commanderPompe(false);
    Serial.println("SECURITE: TEMPERATURE ELEVEE !");
    return;
  }

  // MODE AUTO
  if (pumpMode == "AUTO") {

    if (soilMoisture < SOIL_START) {
      commanderPompe(true);
    }

    else if (soilMoisture >= SOIL_STOP) {
      commanderPompe(false);
    }
  }

  // MODE MANUEL
  else if (pumpMode == "MANUEL") {

    if (manualPumpRequest) {
      commanderPompe(true);
    } else {
      commanderPompe(false);
    }
  }
}

// =====================================
// 14. SETUP
// =====================================
void setup() {

  Serial.begin(115200);

  analogReadResolution(12);

  pinMode(WATER_PIN, INPUT);
  pinMode(SOIL_PIN, INPUT);

  pinMode(RELAY_PIN, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_GREEN, OUTPUT);

  digitalWrite(RELAY_PIN, RELAY_OFF);
  digitalWrite(LED_RED, LOW);
  digitalWrite(LED_GREEN, LOW);

  dht.begin();

  connecterWiFi();

  mqttClient.setServer(mqtt_server, mqtt_port);
  mqttClient.setCallback(callback);
  mqttClient.setKeepAlive(30);
  mqttClient.setBufferSize(512);

  Serial.println("--------------------------------");
  Serial.println("SMART IRRIGATION SYSTEM");
  Serial.println("AUTO + MANUEL");
  Serial.println("--------------------------------");
}

// =====================================
// 15. LOOP
// =====================================
void loop() {

  if (WiFi.status() != WL_CONNECTED) {
    commanderPompe(false);
    connecterWiFi();
  }

  if (!mqttClient.connected()) {
    commanderPompe(false);
    reconnectMQTT();
  }

  mqttClient.loop();

  // =================================
  // WATER LEVEL
  // =================================
  int waterRaw = analogRead(WATER_PIN);
  int waterFiltered = lireMoyenne(WATER_PIN);

  float waterLevel =
    ((float)(waterFiltered - WATER_EMPTY) /
    (WATER_FULL - WATER_EMPTY)) * 100.0;

  waterLevel = constrain(waterLevel, 0.0, 100.0);

  gererLEDs(waterLevel);

  // =================================
  // SOIL MOISTURE
  // =================================
  int soilRaw = analogRead(SOIL_PIN);
  int soilFiltered = lireMoyenne(SOIL_PIN);

  float soilMoisture =
    ((float)(SOIL_DRY_VALUE - soilFiltered) /
    (SOIL_DRY_VALUE - SOIL_WET_VALUE)) * 100.0;

  soilMoisture = constrain(soilMoisture, 0.0, 100.0);

  // =================================
  // DHT11
  // =================================
  float temperature = dht.readTemperature();
  float humidity = dht.readHumidity();

  bool dhtValid =
    !isnan(temperature) && !isnan(humidity);

  // =================================
  // PUMP MANAGEMENT
  // =================================
  gererPompe(
    soilMoisture,
    waterLevel,
    waterRaw,
    temperature,
    dhtValid
  );

  // =================================
  // MQTT PUBLISH EVERY 2 SECONDS
  // =================================
  if (millis() - lastPublish >= PUBLISH_INTERVAL) {

    lastPublish = millis();

    // WATER JSON
    char waterMessage[180];

    snprintf(
      waterMessage,
      sizeof(waterMessage),
      "{\"raw\":%d,\"filtered\":%d,\"level\":%.1f,"
      "\"ledRed\":%s,\"ledGreen\":%s}",
      waterRaw,
      waterFiltered,
      waterLevel,
      lowWaterAlarm ? "true" : "false",
      fullWaterIndicator ? "true" : "false"
    );

    bool waterSent =
      mqttClient.publish(water_topic, waterMessage);

    // SOIL JSON
    char soilMessage[128];

    snprintf(
      soilMessage,
      sizeof(soilMessage),
      "{\"raw\":%d,\"filtered\":%d,\"moisture\":%.1f}",
      soilRaw,
      soilFiltered,
      soilMoisture
    );

    bool soilSent =
      mqttClient.publish(soil_topic, soilMessage);

    // DHT JSON
    bool dhtSent = false;

    if (dhtValid) {

      char dhtMessage[128];

      snprintf(
        dhtMessage,
        sizeof(dhtMessage),
        "{\"temperature\":%.1f,\"humidity\":%.1f}",
        temperature,
        humidity
      );

      dhtSent =
        mqttClient.publish(dht_topic, dhtMessage);
    }

    // PUMP JSON
    char pumpMessage[128];

    snprintf(
      pumpMessage,
      sizeof(pumpMessage),
      "{\"pump\":%s,\"mode\":\"%s\"}",
      pumpState ? "true" : "false",
      pumpMode.c_str()
    );

    bool pumpSent =
      mqttClient.publish(pump_topic, pumpMessage);

    // =================================
    // SERIAL MONITOR
    // =================================
    Serial.println("\n========== SMART IRRIGATION ==========");

    Serial.print("WATER = ");
    Serial.print(waterLevel);
    Serial.println("%");

    Serial.print("SOIL = ");
    Serial.print(soilMoisture);
    Serial.println("%");

    if (dhtValid) {
      Serial.print("TEMPERATURE = ");
      Serial.print(temperature);
      Serial.println(" C");

      Serial.print("HUMIDITY = ");
      Serial.print(humidity);
      Serial.println("%");
    } else {
      Serial.println("DHT11 ERROR !");
    }

    Serial.print("MODE = ");
    Serial.println(pumpMode);

    Serial.print("PUMP = ");
    Serial.println(pumpState ? "ON" : "OFF");

    Serial.print("MQTT WATER = ");
    Serial.println(waterSent ? "SENT" : "FAILED");

    Serial.print("MQTT SOIL = ");
    Serial.println(soilSent ? "SENT" : "FAILED");

    Serial.print("MQTT DHT = ");
    Serial.println(dhtSent ? "SENT" : "FAILED");

    Serial.print("MQTT PUMP = ");
    Serial.println(pumpSent ? "SENT" : "FAILED");

    Serial.println("======================================");
  }

  delay(500);
}
