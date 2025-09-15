#include <WiFi.h>
#include <WebServer.h>
#include "RTClib.h"
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ------------------- WiFi -------------------
const char* SSID = "Wokwi-GUEST";
const char* password = "";

// ------------------- OpenAI API -------------------
const char* openaiApiKey = "b453666eb3d04c1fa7c608375d88f7fc"; // свій ключ

// ------------------- RTC, Sensors -------------------
RTC_DS1307 rtc;
const int POT_PIN = 35;   // Потенціометр → пульс
const int NTC_PIN = 32;   // Аналоговий датчик температури
WebServer server(80);

// ------------------- OLED -------------------
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
TwoWire I2COLED = TwoWire(1);
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &I2COLED);

// ------------------- Дані -------------------
String dataValue = "Loading...";
String recommendation = "No recommendation yet";

float lastTemp = 25.0;
String history[10];  // пам’ять останніх станів
int historyIndex = 0;

// ------------------- HTML -------------------
void sendHtml() {
  String html = R"rawliteral(
  <html>
  <head>
    <meta charset='utf-8'>
    <title>ESP32 Monitor</title>
    <style>
      body { font-family: Arial; background:#f0f0f0; margin:20px; }
      h2 { color:#333; }
      .card { background:#fff; padding:15px; border-radius:10px; box-shadow:0 0 10px rgba(0,0,0,0.2); }
      button { padding:10px 15px; margin-top:10px; border:none; border-radius:5px; background:#4CAF50; color:white; cursor:pointer; }
      button:hover { background:#45a049; }
      pre { font-size:14px; background:#eee; padding:10px; border-radius:5px; }
    </style>
    <script>
      async function updateData() {
        let res = await fetch('/');
        let text = await res.text();
        document.body.innerHTML = text;
      }
      async function getRec() {
        let res = await fetch('/update?value=rec');
        let text = await res.text();
        document.body.innerHTML = text;
      }
      setInterval(updateData, 5000); // автооновлення кожні 5 сек
    </script>
  </head>
  <body>
    <div class='card'>
      <h2>ESP32 Health Monitor</h2>
      <pre>)rawliteral";

  html += dataValue;
  html += R"rawliteral(</pre>
      <p><b>AI Recommendation:</b> )rawliteral" + recommendation + R"rawliteral(</p>
      <button onclick="getRec()">Get Recommendation</button>
    </div>
  </body>
  </html>
  )rawliteral";

  server.send(200, "text/html", html);
}

void handleRoot() { sendHtml(); }

// ------------------- GPT запит -------------------
void request_gpt(String prompt) {
  DynamicJsonDocument jsonDocument(4096);
  jsonDocument["model"] = "gpt-3.5-turbo";
  JsonArray messages = jsonDocument.createNestedArray("messages");

  JsonObject sys = messages.createNestedObject();
  sys["role"] = "system";
  sys["content"] = "You are an AI system that analyzes health data (temperature, heart rate). "
                   "You remember recent values. If there are sudden unrealistic jumps (e.g. -1C to 100C instantly), "
                   "treat them as anomalies and ignore them in your advice.";

  // Додаємо історію в prompt
  String historyPrompt = "Recent data history:\n";
  for (int i = 0; i < 10; i++) {
    if (history[i] != "") historyPrompt += history[i] + "\n";
  }

  JsonObject usr = messages.createNestedObject();
  usr["role"] = "user";
  usr["content"] = historyPrompt + "\nCurrent data:\n" + prompt;

  HTTPClient http;
  String apiUrl = "https://artificialintelligence.openai.azure.com/openai/deployments/test/chat/completions?api-version=2023-05-15";
  http.begin(apiUrl);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("api-key", openaiApiKey);

  String body;
  serializeJson(jsonDocument, body);

  int httpCode = http.POST(body);
  if (httpCode == 200) {
    String response = http.getString();
    DynamicJsonDocument resDoc(8192);
    deserializeJson(resDoc, response);
    recommendation = resDoc["choices"][0]["message"]["content"].as<String>();
    Serial.println("AI Recommendation: " + recommendation);
  } else {
    recommendation = "Failed: " + String(httpCode);
    Serial.println(recommendation);
  }
  http.end();
}

void handleUpdate() {
  if (server.hasArg("value")) {
    if (server.arg("value") == "rec") {
      request_gpt(dataValue);
    }
  }
  sendHtml();
}

// ------------------- Temperature Sensor -------------------
float getTemperature() {
  const float BETA = 3950;
  int analogValue = analogRead(NTC_PIN);
  float celsius = 1 / (log(1 / (4095. / analogValue - 1)) / BETA + 1.0 / 298.15) - 273.15;
  return celsius;
}

// ------------------- SETUP -------------------
void setup() {
  Serial.begin(115200);
  pinMode(NTC_PIN, INPUT);

  // RTC
  Wire.begin(21, 22);
  if (!rtc.begin()) Serial.println("Couldn't find RTC");

  // OLED
  I2COLED.begin(14, 12);
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) Serial.println("SSD1306 fail");
  display.clearDisplay();

  // WiFi
  WiFi.begin(SSID, password);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println("\nConnected, IP: " + WiFi.localIP().toString());

  // WebServer
  server.on("/", handleRoot);
  server.on("/update", handleUpdate);
  server.begin();
}

// ------------------- LOOP -------------------
void loop() {
  server.handleClient();

  // RTC
  DateTime now = rtc.now();
  String Time = String(now.hour()) + ":" + String(now.minute()) + ":" + String(now.second());

  // Temperature with anomaly check
  float temp = getTemperature();
  bool anomaly = abs(temp - lastTemp) > 20.0;  // якщо різниця >20C → аномалія
  if (!anomaly) lastTemp = temp;

  String Temp = anomaly ? "ANOMALY!" : String(temp, 1) + " C";

  // Potentiometer → Heart Rate (BPM)
  int potValue = analogRead(POT_PIN);
  int bpm = map(potValue, 0, 4095, 60, 180); // 60–180 bpm
  String HeartRate = String(bpm) + " bpm";

  // Формуємо дані
  dataValue = "Time: " + Time + "\n" +
              "Heart Rate: " + HeartRate + "\n" +
              "Temperature: " + Temp + "\n";

  // Зберігаємо в історію
  history[historyIndex] = dataValue;
  historyIndex = (historyIndex + 1) % 10;

  // OLED
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(0,0);
  display.println("Health Monitor");
  display.println("Time: " + Time);
  display.println("Heart: " + HeartRate);
  display.println("Temp: " + Temp);
  display.display();

  delay(1000);
}
