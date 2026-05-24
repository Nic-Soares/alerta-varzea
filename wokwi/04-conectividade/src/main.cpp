#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

// Edite aqui com suas credenciais de teste.
// No Wokwi, o WiFi padrao e Wokwi-GUEST.
static const char* WIFI_SSID = "Wokwi-GUEST";
static const char* WIFI_PASS = "";

static const char* TG_TOKEN = "8657303696:AAEH8z1SHdXRUjoR1eG9J7AQDrFbAZKLLTM";
static const char* TG_CHAT_ID = "7021276298";

#define BLYNK_TEMPLATE_ID "TMPL2BF-VedMX"
#define BLYNK_TEMPLATE_NAME "Monitoramento do Alerta Alagamento"
#define BLYNK_AUTH_TOKEN "qocCMWII4rxHW_4LHnmdUPr1fG8esWKH"

static const char* BLYNK_TOKEN = BLYNK_AUTH_TOKEN;

static const char* TS_API_KEY = "RW9K1SV7OCHCG6CO";
static const char* TS_CHANNEL = "3392176";

static constexpr uint32_t WIFI_RETRY_DELAY_MS = 5000UL;
static constexpr uint8_t WIFI_RETRY_COUNT = 3;
static constexpr uint32_t TEST_INTERVAL_MS = 30000UL;

bool hasValue(const char* value) {
  return value != nullptr && value[0] != '\0';
}

void printHttpResult(const char* label, int code) {
  Serial.print(label);
  Serial.print(" HTTP=");
  Serial.println(code);
}

bool connectWifi() {
  Serial.print("WiFi conectando em ");
  Serial.println(WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  for (uint8_t attempt = 1; attempt <= WIFI_RETRY_COUNT; ++attempt) {
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_RETRY_DELAY_MS) {
      delay(250);
    }

    if (WiFi.status() == WL_CONNECTED) {
      Serial.print("WiFi OK, IP=");
      Serial.println(WiFi.localIP());
      return true;
    }

    Serial.print("WiFi tentativa ");
    Serial.print(attempt);
    Serial.println(" falhou");

    if (attempt < WIFI_RETRY_COUNT) {
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }

  Serial.println("WiFi indisponivel - seguindo apenas com diagnostico Serial");
  return false;
}

int sendTelegramTest() {
  if (!hasValue(TG_TOKEN) || !hasValue(TG_CHAT_ID)) {
    Serial.println("Telegram pulado: TG_TOKEN ou TG_CHAT_ID vazio");
    return -1;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  const String url = String("https://api.telegram.org/bot") + TG_TOKEN + "/sendMessage";

  if (!http.begin(client, url)) {
    Serial.println("Telegram begin falhou");
    return -2;
  }

  http.addHeader("Content-Type", "application/json");
  const String body = String("{\"chat_id\":\"") + TG_CHAT_ID + "\",\"text\":\"Wokwi 04: teste de conectividade Telegram\"}";
  const int code = http.POST(body);
  printHttpResult("Telegram", code);
  http.end();
  return code;
}

int sendBlynkTest() {
  if (!hasValue(BLYNK_TOKEN)) {
    Serial.println("Blynk pulado: BLYNK_TOKEN vazio");
    return -1;
  }

  WiFiClientSecure client;
  client.setInsecure();

  const int value = random(0, 101);

  HTTPClient http;
  const String url = String("https://blynk.cloud/external/api/update?token=") + BLYNK_TOKEN + "&V0=" + value;

  if (!http.begin(client, url)) {
    Serial.println("Blynk begin falhou");
    return -2;
  }

  const int code = http.GET();
  Serial.print("Blynk V0=");
  Serial.println(value);
  printHttpResult("Blynk", code);
  http.end();
  return code;
}

int sendThingSpeakTest() {
  if (!hasValue(TS_API_KEY) || !hasValue(TS_CHANNEL)) {
    Serial.println("ThingSpeak pulado: TS_API_KEY ou TS_CHANNEL vazio");
    return -1;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  const String url = String("https://api.thingspeak.com/update?api_key=") + TS_API_KEY + "&field1=42&field2=1";

  if (!http.begin(client, url)) {
    Serial.println("ThingSpeak begin falhou");
    return -2;
  }

  const int code = http.GET();
  printHttpResult("ThingSpeak", code);
  http.end();
  return code;
}

void setup() {
  Serial.begin(115200);
  delay(500);

  randomSeed(micros());

  Serial.println("04-conectividade: WiFi + Telegram + Blynk + ThingSpeak");
  connectWifi();
}

void loop() {
  static unsigned long lastRunMs = 0;

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi caiu - tentando reconectar");
    connectWifi();
  }

  if (millis() - lastRunMs < TEST_INTERVAL_MS) {
    delay(250);
    return;
  }

  lastRunMs = millis();

  Serial.println("--- rodada de teste de conectividade ---");
  sendTelegramTest();
  sendBlynkTest();
  sendThingSpeakTest();
  Serial.println("--- fim da rodada ---");
}
