#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <DHT.h>
#include <Wire.h>
#include <BH1750.h>
#include "secrets.h"

// ----------------- SENSOR CONFIG ----------------------
#define DHTPIN 4
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

BH1750 lightMeter;

// ----------------- GLOBAL SHARED ----------------------
float g_temp = 0;
float g_humi = 0;
float g_lux  = 0;

SemaphoreHandle_t dataMutex;

// ----------------- TASK HANDLERS ----------------------
TaskHandle_t dhtTaskH, bhTaskH, beebotteTaskH, telegramTaskH;

// ----------------- WIFI CONNECT ----------------------
void connectWiFi() {
  Serial.printf("Connecting to %s", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected! IP: " + WiFi.localIP().toString());
}

// ----------------- HTTP POST (Beebotte, HTTP NO SSL) ----------------------
void httpPOST_Beebotte(String url, String json) {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  http.begin(url);                         // HTTP (port 80), NO SSL
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Auth-Token", "token_43vqVd4tkDNo7jZj");

  int code = http.POST(json);
  Serial.printf("[Beebotte] POST %s -> %d\n", url.c_str(), code);

  String resp = http.getString();
  if (resp.length()) Serial.println(resp);

  http.end();
}

// ----------------- HTTP GET (Telegram) ----------------------
void httpGET_Telegram(String url) {
  HTTPClient http;
  http.begin(url);
  int code = http.GET();

  Serial.printf("[Telegram] GET -> %d\n", code);
  Serial.println(http.getString());

  http.end();
}

// ----------------- SEND TO BEEBOTTE ----------------------
void sendToBeebotte(const char *resource, float value) {
  if (isnan(value)) {
    Serial.printf("[SKIP] %s is NaN\n", resource);
    return;
  }

  String url =
    "http://api.beebotte.com/v1/data/write/" +   // <-- PAKAI HTTP
    String(BBT_CHANNEL) + "/" + resource;

  String payload = "{\"data\":" + String(value, 2) + "}";

  httpPOST_Beebotte(url, payload);
}

// ----------------- SEND TO TELEGRAM ----------------------
void sendToTelegram(String msg) {
  msg.replace(" ", "%20");
  msg.replace("\n", "%0A");

  String url = "https://api.telegram.org/bot" + String(BOT_TOKEN) +
               "/sendMessage?chat_id=" + CHAT_ID + "&text=" + msg;

  httpGET_Telegram(url);
}

// ----------------- TASK: DHT11 ----------------------
void dhtTask(void *p) {
  for(;;) {
    float t = dht.readTemperature();
    float h = dht.readHumidity();

    if (!isnan(t) && !isnan(h)) {
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      g_temp = t;
      g_humi = h;
      xSemaphoreGive(dataMutex);

      Serial.printf("DHT → T: %.2f°C  H: %.2f%%\n", t, h);
    }

    vTaskDelay(3000 / portTICK_PERIOD_MS);
  }
}

// ----------------- TASK: BH1750 ----------------------
void bhTask(void *p) {
  for(;;) {
    float lux = lightMeter.readLightLevel();

    if (lux > 0) {
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      g_lux = lux;
      xSemaphoreGive(dataMutex);

      Serial.printf("BH1750 → Lux: %.2f\n", lux);
    }

    vTaskDelay(2000 / portTICK_PERIOD_MS);
  }
}

// ----------------- TASK: SEND TO BEEBOTTE ----------------------
void beebotteTask(void *p) {
  for(;;) {
    float t, h, l;

    xSemaphoreTake(dataMutex, portMAX_DELAY);
    t = g_temp;
    h = g_humi;
    l = g_lux;
    xSemaphoreGive(dataMutex);

    sendToBeebotte("Temperature", t);
    sendToBeebotte("Humidity", h);   // <-- SESUAI CHANNEL
    sendToBeebotte("Lux", l);

    Serial.println("Beebotte Updated.");

    vTaskDelay(10000 / portTICK_PERIOD_MS);
  }
}

// ----------------- TASK: SEND TELEGRAM ----------------------
void telegramTask(void *p) {
  for(;;) {
    float t, h, l;

    xSemaphoreTake(dataMutex, portMAX_DELAY);
    t = g_temp;
    h = g_humi;
    l = g_lux;
    xSemaphoreGive(dataMutex);

    String msg =
      "📡 ESP32 Report\n"
      "Temp: " + String(t, 2) + " °C\n"
      "Humi: " + String(h, 2) + " %\n"
      "Lux : " + String(l, 2) + " lx";

    sendToTelegram(msg);

    Serial.println("Telegram Sent!");
    vTaskDelay(60000 / portTICK_PERIOD_MS);
  }
}

// ----------------- SETUP ----------------------
void setup() {
  Serial.begin(115200);
  delay(500);

  dht.begin();
  Wire.begin();
  lightMeter.begin();

  dataMutex = xSemaphoreCreateMutex();

  connectWiFi();

  xTaskCreatePinnedToCore(dhtTask, "dhtTask", 4096, NULL, 1, &dhtTaskH, 1);
  xTaskCreatePinnedToCore(bhTask, "bhTask", 4096, NULL, 1, &bhTaskH, 1);
  xTaskCreatePinnedToCore(beebotteTask, "beebotteTask", 6144, NULL, 1, &beebotteTaskH, 1);
  xTaskCreatePinnedToCore(telegramTask, "telegramTask", 6144, NULL, 1, &telegramTaskH, 1);
}

void loop() {
  vTaskDelay(1000);
}
