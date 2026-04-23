#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <time.h>
#include "secrets.h"

// ========================
// PIN SETUP
// ========================
#define LED_PIN 4

// ========================
// UART TEST CONFIG
// Jumper GPIO43 to GPIO44
// ========================
#define UART_TX    43
#define UART_RX    44
#define UART_BAUD  115200

// ========================
// GPIO LOOPBACK TEST
// Jumper GPIO10 to GPIO11
// ========================
#define GPIO_OUT_PIN 10
#define GPIO_IN_PIN  11

// ========================
// NTP CONFIG
// ========================
#define NTP_SERVER  "pool.ntp.org"
#define UTC_OFFSET  -25200    // UTC-7 MST Arizona
#define DST_OFFSET  0

// ========================
// GLOBALS
// ========================
WebServer server(80);

unsigned long lastBlink   = 0;
bool ledState             = false;
unsigned long bootTime    = 0;
unsigned long connectTime = 0;
int wifiRSSI              = 0;
String connectedAt        = "";
String connectedBSSID     = "";
int connectedChannel      = 0;

// Scan results
struct APInfo {
  String ssid;
  String bssid;
  int    rssi;
  int    channel;
};

#define MAX_APS 10
APInfo apList[MAX_APS];
int apCount = 0;

// Test results
struct TestResult {
  String name;
  bool   passed;
  String detail;
};

#define MAX_RESULTS 20
TestResult results[MAX_RESULTS];
int resultCount = 0;

// ========================
// TEST HELPERS
// ========================
void addResult(String name, bool passed, String detail) {
  if (resultCount < MAX_RESULTS) {
    results[resultCount++] = {name, passed, detail};
  }
  Serial.print(passed ? "[PASS] " : "[FAIL] ");
  Serial.print(name);
  Serial.print(" - ");
  Serial.println(detail);
}

// ========================
// GPIO LOOPBACK TEST
// ========================
void runGPIOTest() {
  Serial.println("\n--- GPIO LOOPBACK TEST ---");

  pinMode(GPIO_OUT_PIN, OUTPUT);
  pinMode(GPIO_IN_PIN,  INPUT);

  digitalWrite(GPIO_OUT_PIN, HIGH);
  delay(10);
  bool highOk = digitalRead(GPIO_IN_PIN) == HIGH;

  digitalWrite(GPIO_OUT_PIN, LOW);
  delay(10);
  bool lowOk = digitalRead(GPIO_IN_PIN) == LOW;

  pinMode(GPIO_OUT_PIN, INPUT);
  pinMode(GPIO_IN_PIN,  INPUT);

  if (highOk && lowOk) {
    addResult("GPIO Loopback", true,
      "GPIO10->GPIO11 HIGH/LOW both passed");
  } else if (!highOk && !lowOk) {
    addResult("GPIO Loopback", false,
      "Both HIGH and LOW failed - is GPIO10 jumpered to GPIO11?");
  } else {
    addResult("GPIO Loopback", false,
      String("HIGH: ") + (highOk ? "OK" : "FAIL") +
      " LOW: "         + (lowOk  ? "OK" : "FAIL"));
  }
}

// ========================
// UART LOOPBACK TEST
// ========================
void runUARTTest() {
  Serial.println("\n--- UART LOOPBACK TEST ---");

  Serial2.begin(UART_BAUD, SERIAL_8N1, UART_RX, UART_TX);
  delay(100);

  String testString = "UART_LOOPBACK_TEST";
  Serial2.print(testString);
  delay(100);

  String received = "";
  unsigned long timeout = millis() + 1000;
  while (millis() < timeout) {
    if (Serial2.available()) {
      received += (char)Serial2.read();
      if (received.length() >= testString.length()) break;
    }
  }

  Serial2.end();

  if (received == testString) {
    addResult("UART Loopback", true,
      "TX(GPIO43)->RX(GPIO44) OK - sent & received: " + testString);
  } else if (received.length() == 0) {
    addResult("UART Loopback", false,
      "No data - is GPIO43 jumpered to GPIO44?");
  } else {
    addResult("UART Loopback", false,
      "Mismatch - sent: " + testString + " got: " + received);
  }
}

// ========================
// WIFI SCAN
// Stores results for display on web page
// ========================
void scanNetworks() {
  Serial.println("Scanning for networks...");
  int n = WiFi.scanNetworks();
  apCount = 0;

  Serial.print("Networks found: ");
  Serial.println(n);

  for (int i = 0; i < n && i < MAX_APS; i++) {
    apList[apCount++] = {
      WiFi.SSID(i),
      WiFi.BSSIDstr(i),
      WiFi.RSSI(i),
      WiFi.channel(i)
    };

    Serial.print(i + 1);
    Serial.print(": ");
    Serial.print(WiFi.SSID(i));
    Serial.print(" BSSID:");
    Serial.print(WiFi.BSSIDstr(i));
    Serial.print(" (");
    Serial.print(WiFi.RSSI(i));
    Serial.print(" dBm) Ch:");
    Serial.print(WiFi.channel(i));
    Serial.println(WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? " OPEN" : " SECURED");

    if (WiFi.SSID(i) == ssid) {
      Serial.println("  ^^^ TARGET NETWORK ^^^");
    }
  }
  Serial.println("Scan complete.");
  Serial.println("------------------------");
}

// ========================
// HELPERS
// ========================
String formatUptime(unsigned long ms) {
  unsigned long sec = ms / 1000;
  unsigned long min = sec / 60;
  unsigned long hr  = min / 60;
  sec = sec % 60;
  min = min % 60;

  char buf[32];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", hr, min, sec);
  return String(buf);
}

String getClockTime() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return "NTP sync failed";
  char buf[32];
  snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
    timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  return String(buf);
}

// ========================
// HTML PAGE
// ========================
String getHTML() {
  unsigned long now = millis();

  String html = "<!DOCTYPE html><html><head>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<meta http-equiv='refresh' content='3'>";
  html += "<style>";
  html += "body{font-family:Arial;text-align:center;}";
  html += ".box{margin:20px;padding:20px;border:1px solid #ccc;border-radius:10px;}";
  html += ".pass{color:green;font-weight:bold;}";
  html += ".fail{color:red;font-weight:bold;}";
  html += ".connected{background:#e8f5e9;}";
  html += "table{width:100%;border-collapse:collapse;}";
  html += "td,th{padding:8px;border:1px solid #ccc;text-align:left;}";
  html += "th{background:#f0f0f0;}";
  html += "</style></head><body>";

  html += "<h2>ESP32-S3 SuperMini Validation</h2>";

  // Status box
  html += "<div class='box'>";
  html += "<b>Current Time:</b> "   + getClockTime()                  + "<br>";
  html += "<b>Connected at:</b> "   + connectedAt                     + "<br>";
  html += "<b>Connected for:</b> "  + formatUptime(now - connectTime) + "<br>";
  html += "<b>Uptime:</b> "         + formatUptime(now - bootTime)    + "<br>";
  html += "<b>IP:</b> "             + WiFi.localIP().toString()       + "<br>";
  html += "<b>SSID:</b> "           + String(ssid)                    + "<br>";
  html += "<b>AP BSSID:</b> "       + connectedBSSID                  + "<br>";
  html += "<b>AP Channel:</b> "     + String(connectedChannel)        + "<br>";
  html += "<b>RSSI:</b> "           + String(wifiRSSI)                + " dBm<br>";
  html += "<b>Signal:</b> ";
  if      (wifiRSSI > -60) html += "Excellent";
  else if (wifiRSSI > -70) html += "Good";
  else if (wifiRSSI > -80) html += "Fair";
  else                     html += "Weak";
  html += "</div>";

  // AP scan results
  html += "<div class='box'>";
  html += "<h3>Access Points Found at Boot</h3>";
  html += "<table><tr><th>SSID</th><th>BSSID</th><th>RSSI</th><th>Ch</th><th>Connected</th></tr>";

  for (int i = 0; i < apCount; i++) {
    bool isConnected = (apList[i].bssid == connectedBSSID);
    html += "<tr" + String(isConnected ? " class='connected'" : "") + ">";
    html += "<td>" + apList[i].ssid    + "</td>";
    html += "<td>" + apList[i].bssid   + "</td>";
    html += "<td>" + String(apList[i].rssi) + " dBm</td>";
    html += "<td>" + String(apList[i].channel) + "</td>";
    html += "<td>" + String(isConnected ? "YES" : "") + "</td>";
    html += "</tr>";
  }
  html += "</table></div>";

  // Test results table
  html += "<div class='box'>";
  html += "<h3>Hardware Validation Tests</h3>";
  html += "<table><tr><th>Test</th><th>Result</th><th>Detail</th></tr>";

  for (int i = 0; i < resultCount; i++) {
    html += "<tr>";
    html += "<td>" + results[i].name + "</td>";
    html += "<td class='" + String(results[i].passed ? "pass" : "fail") + "'>";
    html += results[i].passed ? "PASS" : "FAIL";
    html += "</td>";
    html += "<td>" + results[i].detail + "</td>";
    html += "</tr>";
  }

  html += "</table></div>";
  html += "</body></html>";
  return html;
}

// ========================
// WEB HANDLER
// ========================
void handleRoot() {
  wifiRSSI = WiFi.RSSI();
  server.send(200, "text/html", getHTML());
}

// ========================
// SETUP
// ========================
void setup() {
  pinMode(LED_PIN, OUTPUT);

  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(2000);

  Serial.println("\n========================");
  Serial.println("ESP32-S3 VALIDATION v1.0");
  Serial.println("========================");

  bootTime = millis();

  // WiFi
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(100);
  scanNetworks();

  Serial.print("Connecting to: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  int retry = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    retry++;
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));

    if (retry > 30) {
      Serial.println("\nWiFi FAILED");
      Serial.print("Status code: ");
      Serial.println(WiFi.status());
      return;
    }
  }

  connectTime      = millis();
  connectedBSSID   = WiFi.BSSIDstr();
  connectedChannel = WiFi.channel();
  wifiRSSI         = WiFi.RSSI();

  configTime(UTC_OFFSET, DST_OFFSET, NTP_SERVER);
  Serial.println("\nSyncing NTP time...");
  delay(1500);

  connectedAt = getClockTime();

  Serial.println("WiFi CONNECTED");
  Serial.print("Connected at: ");
  Serial.println(connectedAt);
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
  Serial.print("AP BSSID: ");
  Serial.println(connectedBSSID);
  Serial.print("AP Channel: ");
  Serial.println(connectedChannel);
  Serial.print("RSSI: ");
  Serial.print(wifiRSSI);
  Serial.println(" dBm");

  // Run hardware tests after WiFi
  runGPIOTest();
  runUARTTest();

  server.on("/", handleRoot);
  server.begin();

  Serial.println("Web server started");
  Serial.println("========================\n");

  digitalWrite(LED_PIN, HIGH);
}

// ========================
// LOOP
// ========================
void loop() {
  server.handleClient();

  if (millis() - lastBlink > 1000) {
    lastBlink = millis();
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState);
  }
}