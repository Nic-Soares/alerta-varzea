#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>

#include "config/Config.h"
#include "core/Sensors.h"
#include "core/StateMachine.h"
#include "core/Actuators.h"
#include "connectivity/AlertQueue.h"
#include "connectivity/TelegramClient.h"
#include "connectivity/BlynkClient.h"
#include "connectivity/ThingSpeakClient.h"
#include "power/SleepManager.h"
#include "power/HealthCheck.h"

// --- Globals ---
static Preferences      prefs;
static PersistedConfig  cfg;
static StateMachine     sm;
static AlertQueue       alertQueue;
static TelegramClient   telegram;
static BlynkClient      blynk;
static ThingSpeakClient thingspeak;

static bool wifiOk    = false;
static bool boiaOkFlg = true;
static bool sensorOkFlg = true;

static volatile bool          boiaFlag = false;
static volatile unsigned long boiaTick = 0;

static unsigned long lastAlertMs   = 0;
static unsigned long lastHealthMs  = 0;
static unsigned long lastWifiRetry = 0;
static unsigned long lastCycleMs   = 0;

// --- ISR (N04) ---
void IRAM_ATTR onBoiaISR() {
    boiaTick = millis();
    boiaFlag = true;
}

// ============================================================
// NVS
// ============================================================
static void loadConfig() {
    prefs.begin(PREFS_NS, false);

    if (prefs.getUChar("schema", 0) != PREFS_SCHEMA) {
        prefs.putUChar("schema",      PREFS_SCHEMA);
        prefs.putFloat("T_WARN",      cfg.tWarn);
        prefs.putFloat("T_CRIT",      cfg.tCrit);
        prefs.putFloat("HYST",        cfg.hyst);
        prefs.putULong("DEBOUNCE_MS", cfg.debounceMs);
        prefs.putULong("HC_INTERVAL", cfg.hcIntervalSec);
        prefs.putULong("ALERT_CD",    cfg.alertCdSec);
        prefs.putUChar("FALHA_MAX",   cfg.sensorFalhaMax);
        prefs.putUChar("LEIT_CICLO",  cfg.leiturasCiclo);
        prefs.putUChar("LEIT_MIN",    cfg.leiturasMin);
        prefs.putULong("SLEEP_INT",   cfg.sleepIntervalSec);
        prefs.putULong("bootCount",   0);
        prefs.putULong("healthCount", 0);
    }

    cfg.tWarn            = prefs.getFloat ("T_WARN",      cfg.tWarn);
    cfg.tCrit            = prefs.getFloat ("T_CRIT",      cfg.tCrit);
    cfg.hyst             = prefs.getFloat ("HYST",        cfg.hyst);
    cfg.debounceMs       = prefs.getULong ("DEBOUNCE_MS", cfg.debounceMs);
    cfg.hcIntervalSec    = prefs.getULong ("HC_INTERVAL", cfg.hcIntervalSec);
    cfg.alertCdSec       = prefs.getULong ("ALERT_CD",    cfg.alertCdSec);
    cfg.sensorFalhaMax   = prefs.getUChar ("FALHA_MAX",   cfg.sensorFalhaMax);
    cfg.leiturasCiclo    = prefs.getUChar ("LEIT_CICLO",  cfg.leiturasCiclo);
    cfg.leiturasMin      = prefs.getUChar ("LEIT_MIN",    cfg.leiturasMin);
    cfg.sleepIntervalSec = prefs.getULong ("SLEEP_INT",   cfg.sleepIntervalSec);
    cfg.bootCount        = prefs.getULong ("bootCount",   0);
    cfg.healthCount      = prefs.getULong ("healthCount", 0);

    prefs.getString("TG_TOKEN",    cfg.tgToken,    sizeof(cfg.tgToken));
    prefs.getString("TG_CHAT_ID",  cfg.tgChatId,   sizeof(cfg.tgChatId));
    prefs.getString("BLYNK_TOKEN", cfg.blynkToken, sizeof(cfg.blynkToken));
    prefs.getString("TS_API_KEY",  cfg.tsApiKey,   sizeof(cfg.tsApiKey));
    prefs.getString("TS_CHANNEL",  cfg.tsChannel,  sizeof(cfg.tsChannel));
    prefs.getString("WIFI_SSID",   cfg.wifiSsid,   sizeof(cfg.wifiSsid));
    prefs.getString("WIFI_PASS",   cfg.wifiPass,   sizeof(cfg.wifiPass));

    prefs.end();
}

static void saveCounters() {
    prefs.begin(PREFS_NS, false);
    prefs.putULong("bootCount",   cfg.bootCount);
    prefs.putULong("healthCount", cfg.healthCount);
    prefs.end();
}

// ============================================================
// WiFi (N09)
// ============================================================
static bool connectWifi() {
    if (cfg.wifiSsid[0] == '\0') {
        Serial.println("WiFi: WIFI_SSID vazio no NVS");
        wifiOk = false;
        return false;
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
    Serial.print("WiFi: conectando em "); Serial.println(cfg.wifiSsid);

    for (uint8_t attempt = 1; attempt <= 3; attempt++) {
        unsigned long t0 = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - t0 < 5000UL) {
            delay(250);
            esp_task_wdt_reset();
        }
        if (WiFi.status() == WL_CONNECTED) {
            wifiOk = true;
            Serial.print("WiFi OK IP="); Serial.println(WiFi.localIP());
            return true;
        }
        Serial.print("WiFi tentativa "); Serial.print(attempt); Serial.println("/3 falhou");
        if (attempt < 3) WiFi.reconnect();
    }

    wifiOk = false;
    Serial.println("WiFi indisponivel — modo local");
    return false;
}

static void tryReconnectWifi() {
    if (wifiOk && WiFi.status() == WL_CONNECTED) return;
    wifiOk = false;
    if (millis() - lastWifiRetry < 30000UL) return;
    lastWifiRetry = millis();

    WiFi.reconnect();
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 5000UL) {
        delay(250);
        esp_task_wdt_reset();
    }
    wifiOk = (WiFi.status() == WL_CONNECTED);
    if (wifiOk) { Serial.print("WiFi reconectado IP="); Serial.println(WiFi.localIP()); }
}

// ============================================================
// AlertQueue drain
// ============================================================
static void drainQueue() {
    if (!wifiOk || WiFi.status() != WL_CONNECTED) return;
    PendingAlert pa;
    while (!alertQueue.empty()) {
        if (!alertQueue.pop(pa)) break;
        String prefixo = "[T+" + String(pa.ts_ms / 1000UL) + "s] ";
        if (!telegram.sendMessage(prefixo + pa.text)) {
            alertQueue.push(pa.text, pa.ts_ms);
            break;
        }
        delay(1000);
        esp_task_wdt_reset();
    }
}

static void sendOrQueue(const String& text) {
    if (wifiOk && WiFi.status() == WL_CONNECTED && telegram.sendMessage(text)) return;
    if (!telegram.hasCredentials()) return;
    alertQueue.push(text.c_str(), millis());
    Serial.print("TG enfileirado | fila="); Serial.println(alertQueue.count());
}

// ============================================================
// Mensagens Telegram
// ============================================================
static String msgSistemaAtivo() {
    return "Monitoramento iniciado. Sistema ativo.";
}

static String msgEncerrado(float dist) {
    char buf[120];
    snprintf(buf, sizeof(buf),
        "Monitoramento encerrado — nivel normalizado (%.1fcm). Retornando ao modo de espera.", dist);
    return buf;
}

static String msgAtencaoEntrada(float dist, float taxa, uint8_t jCount) {
    char buf[200];
    if (taxa > 0.0f && jCount >= 2) {
        float proj = sm.projetarMinutos(dist, cfg.tCrit, taxa);
        if (proj > 0.0f)
            snprintf(buf, sizeof(buf),
                "⚠️ ATENCAO: Nivel em %.1fcm e subindo (%.1f cm/min). Risco em ~%.0f min se a taxa se mantiver.",
                dist, taxa, proj);
        else
            snprintf(buf, sizeof(buf),
                "⚠️ ATENCAO: Nivel em %.1fcm e subindo (%.1f cm/min).", dist, taxa);
    } else {
        snprintf(buf, sizeof(buf), "⚠️ ATENCAO: Nivel em %.1fcm. Calculando taxa...", dist);
    }
    return buf;
}

static String msgAtencaoEstabilizada(float dist, float taxa) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "📊 Nivel estabilizado em %.1fcm na zona de atencao. Taxa atual: %.1f cm/min. Monitorando.",
        dist, taxa);
    return buf;
}

static String msgRiscoEntrada(float dist, float taxa) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "🚨 RISCO: Nivel critico em %.1fcm (%.1f cm/min). Sirene ativada. Considere evacuar a area.",
        dist, taxa);
    return buf;
}

static String msgRiscoCrescente(float dist, float taxa) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "🚨 RISCO CRESCENTE: Nivel em %.1fcm, ainda subindo (%.1f cm/min). Evacue a area imediatamente.",
        dist, taxa);
    return buf;
}

static String msgRiscoEstabilizado(float dist, float taxa) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "⚠️ Nivel estabilizado na zona critica em %.1fcm. Taxa: %.1f cm/min. Sirene permanece ativa. Fique alerta.",
        dist, taxa);
    return buf;
}

static String msgNivelBaixando(float dist, float taxa) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "📉 Nivel comecando a baixar. Atual: %.1fcm. Taxa: %.1f cm/min. Monitorando estabilizacao.",
        dist, taxa);
    return buf;
}

static String msgRetornoAtencao(float dist) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "✅ Nivel retornou a zona de atencao (%.1fcm). Sirene desligada. Ainda acima do normal — monitoramento continua.",
        dist);
    return buf;
}

static String msgRetornoNormal(float dist) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "✅ TUDO CERTO: Nivel voltou ao normal (%.1fcm). Sistema retornando ao modo de espera. Fique seguro.",
        dist);
    return buf;
}

static String msgFalhaBoia(float dist) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "⚠️ AVISO TECNICO: Nivel em %.1fcm mas sensor boia nao acionou. Verificar boia.", dist);
    return buf;
}

static String msgFalhaSensor() {
    return "⚠️ AVISO TECNICO: Sensor ultrass. sem leitura valida. Boia ativa — ha agua. Verificar sensor.";
}

// ============================================================
// Blue LED helper
// ============================================================
static void maintainBlueLed() {
    if (wifiOk && WiFi.status() == WL_CONNECTED) {
        if (!Actuators::getAzulState()) Actuators::setAzulFixo(true);
    } else {
        Actuators::tickAzul(100);  // pisca rapido sem WiFi (N11)
    }
}

// ============================================================
// N07 — Health check (timer wake)
// Retorna false se deve continuar para monitoramento, true se entrou em sleep.
// ============================================================
static void handleTimerWake() {
    cfg.healthCount++;
    saveCounters();
    Actuators::setAzulFixo(true);

    connectWifi();
    if (wifiOk) drainQueue();

    float dist = -1.0f;
    HealthResult hr = HealthCheck::run(cfg, dist);
    Serial.print("health result="); Serial.println((int)hr);

    if (hr == HEALTH_MONITORAR) {
        Serial.println("health: boia ativa — iniciando monitoramento");
        return;  // cai no fluxo de monitoramento em setup()
    }

    if (hr == HEALTH_BOIA_FALHA) {
        boiaOkFlg = false;
        sendOrQueue(msgFalhaBoia(dist < 0 ? 0.0f : dist));
        blynk.updateAll(STANDBY, dist, 0, 0, wifiOk, false, true);
    } else if (hr == HEALTH_SENSOR_FALHA) {
        sensorOkFlg = false;
        sendOrQueue(msgFalhaSensor());
        blynk.updateAll(STANDBY, dist, 0, 0, wifiOk, true, false);
    }

    // Pisca azul rapido por 2s antes de dormir
    for (int i = 0; i < 20; i++) {
        digitalWrite(GPIO_LED_AZL, i % 2 == 0 ? HIGH : LOW);
        delay(100);
        esp_task_wdt_reset();
    }

    SleepManager::enterDeepSleep(cfg.hcIntervalSec);  // never returns
}

// ============================================================
// Debounce e confirmacao da boia (N06)
// ============================================================
static bool confirmarBoiaAtiva() {
    delay(cfg.debounceMs);
    esp_task_wdt_reset();
    return Sensors::boiaAtiva();
}

// ============================================================
// Entrada no monitoramento (N10/N11)
// ============================================================
static void iniciarMonitoramento() {
    sm.configure(cfg.tWarn, cfg.tCrit, cfg.hyst);
    Actuators::setEstado(NORMAL);
    Actuators::setAzulFixo(wifiOk);   // fixo se WiFi, piscara no loop() se sem WiFi

    sendOrQueue(msgSistemaAtivo());
    blynk.updateEstado(NORMAL);
    thingspeak.send(0, NORMAL);

    lastAlertMs  = millis();
    lastHealthMs = millis();
    lastCycleMs  = 0;

    Serial.print("monitoramento ativo | wifi=");
    Serial.println(wifiOk ? "sim" : "nao (modo local)");
}

// ============================================================
// Encerramento do monitoramento (N17 → boia inativa → N03)
// ============================================================
static void encerrarMonitoramento(float lastDist) {
    sendOrQueue(msgEncerrado(lastDist));
    blynk.updateEstado(STANDBY);
    thingspeak.send(lastDist, NORMAL);
    SleepManager::enterDeepSleep(cfg.hcIntervalSec);  // never returns
}

// ============================================================
// N13 → N14/N15/N16: transicao de estado
// ============================================================
static void handleTransicao(SystemState prev, SystemState next, float dist, float taxa) {
    if (prev == next) return;

    Serial.print("transicao "); Serial.print(prev); Serial.print(" -> "); Serial.println(next);

    Actuators::setEstado(next);

    // Mensagens de retorno (desescalada)
    if (next == NORMAL && prev != STANDBY) {
        sendOrQueue(msgRetornoNormal(dist));
        lastAlertMs = 0;
        blynk.updateEstado(NORMAL);
        return;
    }
    if (next == ATENCAO && prev == RISCO) {
        sendOrQueue(msgRetornoAtencao(dist));
        lastAlertMs = millis();
        blynk.updateEstado(ATENCAO);
        return;
    }

    // Escalada — ignora cooldown
    if (next == ATENCAO) {
        sendOrQueue(msgAtencaoEntrada(dist, taxa, sm.getJCount()));
        lastAlertMs = millis();
        blynk.updateEstado(ATENCAO);
        thingspeak.send(dist, ATENCAO);
        return;
    }
    if (next == RISCO) {
        sendOrQueue(msgRiscoEntrada(dist, taxa));
        lastAlertMs = millis();
        blynk.updateEstado(RISCO);
        thingspeak.send(dist, RISCO);
        return;
    }
}

// ============================================================
// Loop de monitoramento — um ciclo de leitura (N12)
// ============================================================
static void monitoringCycle() {
    float dist = Sensors::medirDistanciaFiltrada(cfg.leiturasCiclo, cfg.leiturasMin);

    if (dist < 0.0f) {
        // Leitura invalida neste ciclo
        if (Sensors::getFalhasConsecutivas() >= cfg.sensorFalhaMax) {
            // N08 — falha tecnica do sensor
            sensorOkFlg = false;
            Serial.print("FALHA SENSOR: "); Serial.print(Sensors::getFalhasConsecutivas());
            Serial.println(" leituras invalidas consecutivas, boia ativa");
            sendOrQueue(msgFalhaSensor());
            blynk.updateAll(sm.getState(), -1, 0, 0, wifiOk, true, false);
            // Alertas fisicos permanecem; continua tentando no proximo ciclo
        }
        return;
    }

    // Leitura valida — alimenta janela e maquina de estados
    sensorOkFlg = true;
    sm.addLeitura(dist, millis());

    SystemState prev = sm.getState();
    SystemState next = sm.update(dist);
    float taxa = sm.calcularTaxa();

    handleTransicao(prev, next, dist, taxa);

    // Deteccao de nivel baixando (dentro do mesmo estado)
    if (taxa < 0.0f && sm.taxaAnterior >= 0.0f && !sm.nivelBaixandoReportado
            && (next == ATENCAO || next == RISCO)) {
        sm.nivelBaixandoReportado = true;
        sendOrQueue(msgNivelBaixando(dist, taxa));
        lastAlertMs = millis();
    }
    // Reset da flag quando taxa volta a subir
    if (taxa >= 0.0f && sm.nivelBaixandoReportado) sm.nivelBaixandoReportado = false;
    sm.taxaAnterior = taxa;

    // Estabilizacao (flags reseta em transicao de estado pelo StateMachine)
    if (!sm.estabilizacaoReportada && sm.verificarEstabilizacao(taxa)
            && (next == ATENCAO || next == RISCO)) {
        sm.estabilizacaoReportada = true;
        if (next == ATENCAO) sendOrQueue(msgAtencaoEstabilizada(dist, taxa));
        else                 sendOrQueue(msgRiscoEstabilizado(dist, taxa));
        lastAlertMs = millis();
    }

    // Alertas periodicos por cooldown em RISCO (N16)
    if (next == RISCO && prev == RISCO) {
        unsigned long cdMs = (unsigned long)cfg.alertCdSec * 1000UL;
        if (millis() - lastAlertMs >= cdMs) {
            if (taxa > 0.0f) sendOrQueue(msgRiscoCrescente(dist, taxa));
            else             sendOrQueue(msgRiscoEstabilizado(dist, taxa));
            lastAlertMs = millis();
        }
    }

    // Cooldown periodico em ATENCAO
    if (next == ATENCAO && prev == ATENCAO) {
        unsigned long cdMs = (unsigned long)cfg.alertCdSec * 1000UL;
        if (millis() - lastAlertMs >= cdMs) {
            sendOrQueue(msgAtencaoEntrada(dist, taxa, sm.getJCount()));
            lastAlertMs = millis();
        }
    }

    // Painel (Blynk a cada ciclo; ThingSpeak rate-limitado a 15s)
    float proj = (taxa > 0.0f) ? sm.projetarMinutos(dist, cfg.tCrit, taxa) : -1.0f;
    blynk.updateAll(next, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
    thingspeak.send(dist, next);

    Serial.print("dist="); Serial.print(dist, 1);
    Serial.print("cm | estado="); Serial.print(next);
    Serial.print(" | taxa="); Serial.print(taxa, 1);
    Serial.println("cm/min");
}

// ============================================================
// setup()
// ============================================================
void setup() {
    // GPIO 12 (strapping pin) — LOW antes de qualquer outro configure
    pinMode(GPIO_LED_AML, OUTPUT);
    digitalWrite(GPIO_LED_AML, LOW);

    Serial.begin(SERIAL_BAUD);
    delay(300);
    Serial.println("flood-monitor ESP32 — iniciando");

    Actuators::init();
    Sensors::init();

    loadConfig();
    cfg.bootCount++;
    saveCounters();

    telegram.configure(cfg.tgToken,    cfg.tgChatId);
    blynk.configure(cfg.blynkToken);
    thingspeak.configure(cfg.tsApiKey, cfg.tsChannel);

    esp_task_wdt_add(NULL);
    attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE);

    Serial.print("boot="); Serial.print(cfg.bootCount);
    Serial.print(" | T_WARN="); Serial.print(cfg.tWarn, 1);
    Serial.print(" | T_CRIT="); Serial.print(cfg.tCrit, 1);
    Serial.print(" | HYST=");   Serial.println(cfg.hyst, 1);

    esp_sleep_wakeup_cause_t wakeCause = SleepManager::getWakeupCause();
    Serial.print("wakeCause="); Serial.println((int)wakeCause);

    // N05 — wake por timer: health check
    if (wakeCause == ESP_SLEEP_WAKEUP_TIMER) {
        handleTimerWake();
        // Se retornou: HEALTH_MONITORAR — boia ativa, continua para monitoramento
        connectWifi();
        if (wifiOk) drainQueue();
        if (!confirmarBoiaAtiva()) {
            SleepManager::enterDeepSleep(cfg.hcIntervalSec);
        }
        iniciarMonitoramento();
        return;
    }

    // N04 — wake por IRQ da boia (ou primeiro boot: wakeCause == ESP_SLEEP_WAKEUP_UNDEFINED)
    if (!confirmarBoiaAtiva()) {
        Serial.println("boia inativa apos debounce — deep sleep");
        SleepManager::enterDeepSleep(cfg.hcIntervalSec);
        // never returns
    }

    connectWifi();
    if (wifiOk) drainQueue();
    iniciarMonitoramento();
}

// ============================================================
// loop() — N12 → N13 → N14/15/16 → N17
// ============================================================
void loop() {
    esp_task_wdt_reset();

    maintainBlueLed();
    tryReconnectWifi();
    if (wifiOk) drainQueue();

    // Health check periodico em background (N07 simplificado: apenas WiFi retry)
    if (millis() - lastHealthMs >= (unsigned long)cfg.hcIntervalSec * 1000UL) {
        lastHealthMs = millis();
        cfg.healthCount++;
        saveCounters();
        Serial.println("health check em background");
        if (wifiOk) blynk.updateAll(sm.getState(), -1, 0, 0, true, boiaOkFlg, sensorOkFlg);
    }

    // Ciclo de leitura a cada CYCLE_INTERVAL_MS (N12)
    if (millis() - lastCycleMs >= CYCLE_INTERVAL_MS) {
        lastCycleMs = millis();
        monitoringCycle();
    }

    // N17 — verificar boia ao fim de cada ciclo
    if (!Sensors::boiaAtiva()) {
        Serial.println("boia desativada — encerrando monitoramento");
        float lastDist = Sensors::medirDistanciaFiltrada(1, 1);
        encerrarMonitoramento(lastDist < 0.0f ? 0.0f : lastDist);
        // never returns
    }

    delay(20);
}
