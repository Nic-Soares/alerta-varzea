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

// RTC memory: persiste entre ciclos de deep sleep
RTC_DATA_ATTR static float rtcLastAltura = -1.0f;  // ultima altura enviada aos canais

// --- Globals ---
static Preferences      prefs;
static PersistedConfig  cfg;
static StateMachine     sm;
static AlertQueue       alertQueue;
static TelegramClient   telegram;
static BlynkClient      blynk;
static ThingSpeakClient thingspeak;

static bool wifiOk      = false;
static bool boiaOkFlg   = true;
static bool sensorOkFlg = true;

static volatile bool          boiaFlag = false;
static volatile unsigned long boiaTick = 0;

static unsigned long lastAlertMs      = 0;
static unsigned long lastHealthMs     = 0;
static unsigned long lastWifiRetry    = 0;
static unsigned long lastCycleMs      = 0;
static unsigned long wifiConnectStart = 0;
static bool          dmodReportado    = false; // modo degradado: envia so uma vez por episodio
static unsigned long lastBlynkDataMs  = 0;
static float         lastBlynkDistSent = -1.0f;
static bool          wifiConnecting   = false;
static bool          boiaPrevAtiva    = false;  // detecta reativacao da boia no Caminho C
static uint8_t       normalConsec     = 0;       // ciclos consecutivos em NORMAL antes de sair
static uint8_t       caminhoD_cnt    = 0;        // ciclos de discordancia boia/sensor (Caminho D)
static float         lastValidDist   = -1.0f;   // ultima leitura valida do sensor (atualizada em monitoringCycle)
static uint8_t       boiaFalhaCnt    = 0;        // ciclos consecutivos confirmando falha de boia (B->C)

// Declaracoes antecipadas (forward declarations)
static void drainQueue();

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
        prefs.putUChar("BOIA_MAX",    cfg.boiaFalhaMax);
        prefs.putUChar("LEIT_CICLO",  cfg.leiturasCiclo);
        prefs.putUChar("LEIT_MIN",    cfg.leiturasMin);
        prefs.putULong("SLEEP_INT",   cfg.sleepIntervalSec);
        prefs.putFloat("DIST_MAX",    cfg.distMax);
        prefs.putULong("bootCount",   0);
        prefs.putULong("healthCount", 0);
        // Strings nao persistem via put*/get* numerico — precisam de putString
        prefs.putString("TG_TOKEN",    cfg.tgToken);
        prefs.putString("TG_CHAT_ID",  cfg.tgChatId);
        prefs.putString("BLYNK_TOKEN", cfg.blynkToken);
        prefs.putString("TS_API_KEY",  cfg.tsApiKey);
        prefs.putString("TS_CHANNEL",  cfg.tsChannel);
        prefs.putString("WIFI_SSID",   cfg.wifiSsid);
        prefs.putString("WIFI_PASS",   cfg.wifiPass);
        Serial.println("NVS: schema atualizado e credenciais gravadas");
    }

    cfg.tWarn            = prefs.getFloat ("T_WARN",      cfg.tWarn);
    cfg.tCrit            = prefs.getFloat ("T_CRIT",      cfg.tCrit);
    cfg.hyst             = prefs.getFloat ("HYST",        cfg.hyst);
    cfg.debounceMs       = prefs.getULong ("DEBOUNCE_MS", cfg.debounceMs);
    cfg.hcIntervalSec    = prefs.getULong ("HC_INTERVAL", cfg.hcIntervalSec);
    cfg.alertCdSec       = prefs.getULong ("ALERT_CD",    cfg.alertCdSec);
    cfg.sensorFalhaMax   = prefs.getUChar ("FALHA_MAX",   cfg.sensorFalhaMax);
    cfg.boiaFalhaMax     = prefs.getUChar ("BOIA_MAX",    cfg.boiaFalhaMax);
    cfg.leiturasCiclo    = prefs.getUChar ("LEIT_CICLO",  cfg.leiturasCiclo);
    cfg.leiturasMin      = prefs.getUChar ("LEIT_MIN",    cfg.leiturasMin);
    cfg.sleepIntervalSec = prefs.getULong ("SLEEP_INT",   cfg.sleepIntervalSec);
    cfg.distMax          = prefs.getFloat ("DIST_MAX",    cfg.distMax);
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
            Actuators::tickAzul(250);  // pisca lento durante a espera — sinal de vida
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

// Nao-bloqueante: dispara WiFi.reconnect() e verifica o resultado no proximo ciclo.
// Isso garante que o loop de monitoramento nunca para enquanto o WiFi esta tentando.
static void tryReconnectWifi() {
    // Caso 1: WiFi ja conectado
    if (WiFi.status() == WL_CONNECTED) {
        if (!wifiOk) {
            wifiOk = true;
            wifiConnecting = false;
            Serial.print("WiFi reconectado IP="); Serial.println(WiFi.localIP());
            drainQueue();
        }
        return;
    }

    wifiOk = false;

    // Caso 2: reconnect em andamento — verificar se concluiu ou expirou
    if (wifiConnecting) {
        if (millis() - wifiConnectStart > 10000UL) {
            wifiConnecting = false;
            Serial.println("WiFi: reconnect expirou — modo local continua");
        }
        return;
    }

    // Caso 3: aguardar gate de 30s antes de nova tentativa
    if (millis() - lastWifiRetry < 30000UL) return;

    lastWifiRetry    = millis();
    wifiConnectStart = millis();
    wifiConnecting   = true;
    WiFi.reconnect();
    Serial.println("WiFi: reconnect iniciado (nao bloqueante)");
}

// ============================================================
// AlertQueue drain
// ============================================================
static void drainQueue() {
    if (!wifiOk || WiFi.status() != WL_CONNECTED) return;
    PendingAlert pa;
    while (!alertQueue.empty()) {
        esp_task_wdt_reset();
        if (!alertQueue.pop(pa)) break;
        String prefixo = "[T+" + String(pa.ts_ms / 1000UL) + "s] ";
        if (!telegram.sendMessage(prefixo + pa.text)) {
            alertQueue.push(pa.text, pa.ts_ms);
            break;
        }
        esp_task_wdt_reset();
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
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "Monitoramento encerrado — nivel normalizado (%.1fcm). Retornando ao modo de espera.", altura);
    return buf;
}

static String msgAtencaoEntrada(float dist, float taxa, uint8_t jCount) {
    char buf[200];
    float altura = cfg.distMax - dist;
    if (taxa > 0.0f && jCount >= 2) {
        float proj = sm.projetarMinutos(dist, cfg.tCrit, taxa);
        if (proj > 0.0f)
            snprintf(buf, sizeof(buf),
                "⚠️ ATENCAO: Nivel em %.1fcm e subindo (%.1f cm/min). Risco em ~%.0f min se a taxa se mantiver.",
                altura, taxa, proj);
        else
            snprintf(buf, sizeof(buf),
                "⚠️ ATENCAO: Nivel em %.1fcm e subindo (%.1f cm/min).", altura, taxa);
    } else {
        snprintf(buf, sizeof(buf), "⚠️ ATENCAO: Nivel em %.1fcm. Calculando taxa...", altura);
    }
    return buf;
}

static String msgAtencaoEstabilizada(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "📊 Nivel estabilizado em %.1fcm na zona de atencao. Taxa atual: %.1f cm/min. Monitorando.",
        altura, taxa);
    return buf;
}

static String msgRiscoEntrada(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "🚨 RISCO: Nivel critico em %.1fcm (%.1f cm/min). Sirene ativada. Considere evacuar a area.",
        altura, taxa);
    return buf;
}

static String msgRiscoCrescente(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "🚨 RISCO CRESCENTE: Nivel em %.1fcm, ainda subindo (%.1f cm/min). Evacue a area imediatamente.",
        altura, taxa);
    return buf;
}

static String msgRiscoEstabilizado(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "⚠️ Nivel estabilizado na zona critica em %.1fcm. Taxa: %.1f cm/min. Sirene permanece ativa. Fique alerta.",
        altura, taxa);
    return buf;
}

static String msgNivelBaixando(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "📉 Nivel comecando a baixar. Atual: %.1fcm. Taxa: %.1f cm/min. Monitorando estabilizacao.",
        altura, taxa);
    return buf;
}

static String msgRetornoAtencao(float dist) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "✅ Nivel retornou a zona de atencao (%.1fcm). Sirene desligada. Ainda acima do normal — monitoramento continua.",
        altura);
    return buf;
}

static String msgRetornoNormal(float dist) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "✅ TUDO CERTO: Nivel voltou ao normal (%.1fcm). Sistema retornando ao modo de espera. Fique seguro.",
        altura);
    return buf;
}

static String msgAtencaoStatus(float dist, float taxa) {
    char buf[200];
    float altura = cfg.distMax - dist;
    const char* tendencia = (taxa > 0.5f) ? "subindo" : (taxa < -0.5f) ? "baixando" : "estavel";
    snprintf(buf, sizeof(buf),
        "⚠️ Monitorando: nivel em %.1fcm, tendencia %s (%.1f cm/min). Aguardando normalizacao.",
        altura, tendencia, taxa);
    return buf;
}

static String msgFalhaBoia(float dist) {
    char buf[200];
    float altura = cfg.distMax - dist;
    snprintf(buf, sizeof(buf),
        "⚠️ AVISO TECNICO: Nivel em %.1fcm mas sensor boia nao acionou. Verificar boia.", altura);
    return buf;
}

static String msgFalhaSensor() {
    return "⚠️ AVISO TECNICO: Sensor ultrass. sem leitura valida. Boia ativa — ha agua. Verificar sensor.";
}

// Caminho D: sensor discorda da boia. Nivel estimado = tWarn (limiar que ativou a boia).
static String msgFalhaSensorCaminhoD(float alturaEstimada) {
    char buf[220];
    snprintf(buf, sizeof(buf),
        "⚠️ AVISO TECNICO: Sensor ultrass. nao corresponde a boia. Nivel estimado >= %.1fcm (limiar de acionamento da boia). Verificar sensor.",
        alturaEstimada);
    return buf;
}

// ============================================================
// Blue LED helper
// LED azul: sinaliza o patrao do sistema
// ============================================================
static void maintainBlueLed() {
    unsigned long now = millis();
    bool on = false;
    SystemState estado = sm.getState();

    // PRIORIDADE 1: erros tecnicos (padroes fixos por spec)
    if (!sensorOkFlg) {
        // 3 piscadas rapidas: 150ms ON/OFF por blink, pausa de 600ms → ciclo 1500ms
        long cycle = now % 1500;
        on = (cycle < 900) && (cycle % 300 < 150);
    } else if (!boiaOkFlg) {
        // 2 piscadas rapidas: 150ms ON/OFF por blink, pausa de 600ms → ciclo 1200ms
        long cycle = now % 1200;
        on = (cycle < 600) && (cycle % 300 < 150);
    // PRIORIDADE 2: nivel de alerta (informa a gravidade visualmente)
    } else if (estado == RISCO) {
        // RISCO: piscada rapida continua — urgente
        // 300ms ON, 300ms OFF → ciclo 600ms
        long cycle = now % 600;
        on = (cycle < 300);
    } else if (estado == ATENCAO) {
        // ATENCAO: piscada media — monitoramento ativo
        // 400ms ON, 800ms OFF → ciclo 1200ms
        long cycle = now % 1200;
        on = (cycle < 400);
    } else {
        // NORMAL/STANDBY: 1 piscada lenta periodica — sistema vivo
        // 500ms ON, 1500ms OFF → ciclo 2000ms
        long cycle = now % 2000;
        on = (cycle < 500);
    }

    if (Actuators::getAzulState() != on) {
        Actuators::setAzulFixo(on);
    }
}

// ============================================================
// N07 — Health check (timer wake)
// Retorna false se deve continuar para monitoramento, true se entrou em sleep.
// ============================================================
static void handleTimerWake() {
    cfg.healthCount++;
    saveCounters();

    connectWifi();
    if (wifiOk) drainQueue();

    float dist = -1.0f;
    HealthResult hr = HealthCheck::run(cfg, dist);
    Serial.print("health result="); Serial.println((int)hr);

    if (hr == HEALTH_MONITORAR || hr == HEALTH_BOIA_FALHA) {
        if (hr == HEALTH_BOIA_FALHA) {
            boiaOkFlg = false;
            sendOrQueue(msgFalhaBoia(dist < 0 ? 0.0f : dist));
            esp_task_wdt_reset();
            blynk.updateData(dist < 0 ? 0.0f : dist, cfg.distMax, 0, 0);
            blynk.updateStatus(ATENCAO, false, true);
            esp_task_wdt_reset();
            thingspeak.send(dist < 0 ? 0.0f : dist, cfg.distMax);
        }
        Serial.println("health: iniciando monitoramento (boia ativa ou falha boia)");
        return;  // cai no fluxo de monitoramento em setup()
    }

    if (hr == HEALTH_SENSOR_FALHA) {
        // Health check: sensor sem leitura valida, boia inativa.
        // Nao altera sensorOkFlg global — deep sleep vai resetar RAM de qualquer forma.
        char buf[160];
        snprintf(buf, sizeof(buf),
            "⚠️ AVISO TECNICO: Sensor ultrass. sem leitura valida no health check. Verificar instalacao do sensor.");
        sendOrQueue(buf);
        esp_task_wdt_reset();
        blynk.updateData(dist, cfg.distMax, 0, 0);
        blynk.updateStatus(STANDBY, true, false);
        esp_task_wdt_reset();
    }

    // Padroes de LED ao final do health check.
    // LED Amarelo NAO aparece aqui: e reservado exclusivamente para monitoramento continuo (ATENCAO).
    // HEALTH_OK     → LED Verde fixo + LED Sistema 1 piscada lenta
    // HEALTH_SENSOR → LED Sistema 3 piscadas rapidas (apenas — sem amarelo)
    Actuators::apagaTudo();
    if (hr == HEALTH_OK) {
        // Caminho A: LED Verde fixo enquanto notifica canais, LED Sistema 1 piscada
        digitalWrite(GPIO_LED_VRD, HIGH);
        digitalWrite(GPIO_LED_AZL, HIGH);
        delay(300);
        esp_task_wdt_reset();
        digitalWrite(GPIO_LED_AZL, LOW);
        delay(200);
        esp_task_wdt_reset();
        // Notifica canais com status OK (spec: Caminho A)
        // Dados (V0/ThingSpeak) apenas se altura mudou >= 0.5cm desde o ultimo envio
        float alturaAtual = constrain(cfg.distMax - dist, 0.0f, cfg.distMax);
        bool dadosMudou = (rtcLastAltura < 0.0f) || (fabsf(alturaAtual - rtcLastAltura) >= 0.5f);
        if (dadosMudou) {
            float deltaLog = (rtcLastAltura < 0.0f) ? alturaAtual : fabsf(alturaAtual - rtcLastAltura);
            rtcLastAltura = alturaAtual;
            blynk.updateData(dist, cfg.distMax, 0.0f, 0.0f);
            esp_task_wdt_reset();
            blynk.updateStatus(NORMAL, true, true);
            esp_task_wdt_reset();
            thingspeak.send(dist, cfg.distMax);
            esp_task_wdt_reset();
            Serial.printf("health: dados enviados | altura=%.1fcm (delta=%.1fcm)\n", alturaAtual, deltaLog);
        } else {
            Serial.printf("health: sem mudanca | altura=%.1fcm | ultimo=%.1fcm\n", alturaAtual, rtcLastAltura);
        }
    } else {
        // HEALTH_SENSOR_FALHA: apenas LED Sistema — 3 piscadas longas e visiveis
        // LED Amarelo permanece APAGADO: nao esta em modo ATENCAO de monitoramento
        for (int i = 0; i < 3; i++) {
            digitalWrite(GPIO_LED_AZL, HIGH);
            delay(300);
            esp_task_wdt_reset();
            digitalWrite(GPIO_LED_AZL, LOW);
            delay(200);
            esp_task_wdt_reset();
        }
        delay(400);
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
    // Spec: ao entrar em monitoramento, LED Amarelo fixo imediatamente (Caminhos B, C e D).
    // A maquina de estados parte do STANDBY e avanca na primeira leitura do sensor.
    Actuators::setEstado(ATENCAO);

    // Nao envia "monitoramento iniciado" aqui: a primeira transicao de estado (STANDBY→ATENCAO/RISCO)
    // ja notifica os canais com o nivel real. Evita mensagem duplicada.
    // Blynk e ThingSpeak serao atualizados na primeira transicao via handleTransicao().

    lastAlertMs      = millis();
    lastHealthMs     = millis();
    lastCycleMs      = 0;
    dmodReportado    = false;
    lastBlynkDataMs  = millis();  // forca gap antes do primeiro update periodico
    lastBlynkDistSent = -1.0f;
    rtcLastAltura    = -1.0f;    // forca envio na primeira transicao
    boiaPrevAtiva    = Sensors::boiaAtiva();
    normalConsec     = 0;
    caminhoD_cnt     = 0;
    boiaFalhaCnt     = 0;

    Serial.print("monitoramento ativo | wifi=");
    Serial.println(wifiOk ? "sim" : "nao (modo local)");
}

// ============================================================
// Encerramento do monitoramento (N17 → boia inativa → N03)
// ============================================================
static void encerrarMonitoramento(float lastDist) {
    // Mensagem de encerramento diferenciada por contexto
    if (!sensorOkFlg && lastDist < 0.0f) {
        sendOrQueue("🔚 Monitoramento encerrado — boia desativou. Sensor permaneceu sem leitura valida. Nivel nao confirmado pelo sensor.");
    } else if (!boiaOkFlg) {
        sendOrQueue(msgEncerrado(lastDist));  // Caminho C: sensor voltou ao normal
    } else {
        sendOrQueue(msgEncerrado(lastDist));  // Caminho B: nivel normalizado
    }
    esp_task_wdt_reset();
    blynk.updateData(lastDist < 0 ? 0 : lastDist, cfg.distMax, 0, 0);
    esp_task_wdt_reset();
    blynk.updateStatus(STANDBY, boiaOkFlg, sensorOkFlg);
    esp_task_wdt_reset();
    thingspeak.send(lastDist < 0 ? 0 : lastDist, cfg.distMax);
    esp_task_wdt_reset();
    // Usa sleepIntervalSec para retornar ao standby rapidamente apos o evento.
    // O ext0 da boia acorda imediatamente se o nivel subir de novo.
    SleepManager::enterDeepSleep(cfg.sleepIntervalSec);  // never returns
}

// ============================================================
// N13 → N14/N15/N16: transicao de estado
// ============================================================
static void handleTransicao(SystemState prev, SystemState next, float dist, float taxa) {
    if (prev == next) return;

    Serial.print("transicao "); Serial.print(prev); Serial.print(" -> "); Serial.println(next);

    Actuators::setEstado(next);
    float proj = (taxa > 0.0f) ? sm.projetarMinutos(dist, cfg.tCrit, taxa) : -1.0f;

    // Mensagens de retorno (desescalada)
    if (next == NORMAL && prev != STANDBY) {
        // Sem Telegram aqui: msgEncerrado em encerrarMonitoramento() ja comunica o retorno ao normal.
        lastAlertMs = 0;
        blynk.updateData(dist, cfg.distMax, taxa, proj);
        esp_task_wdt_reset();
        blynk.updateStatus(NORMAL, boiaOkFlg, sensorOkFlg);
        esp_task_wdt_reset();
        thingspeak.send(dist, cfg.distMax);
        esp_task_wdt_reset();
        return;
    }
    if (next == ATENCAO && prev == RISCO) {
        sendOrQueue(msgRetornoAtencao(dist));
        esp_task_wdt_reset();
        lastAlertMs = millis();
        blynk.updateData(dist, cfg.distMax, taxa, proj);
        esp_task_wdt_reset();
        blynk.updateStatus(ATENCAO, boiaOkFlg, sensorOkFlg);
        esp_task_wdt_reset();
        thingspeak.send(dist, cfg.distMax);
        esp_task_wdt_reset();
        return;
    }

    // Escalada de STANDBY: sempre imediato. De NORMAL: respeita cooldown (evita spam em oscilacao de borda).
    if (next == ATENCAO) {
        unsigned long cdMs = (unsigned long)cfg.alertCdSec * 1000UL;
        bool dentroCD = (lastAlertMs > 0 && millis() - lastAlertMs < cdMs);
        if (prev == STANDBY || !dentroCD) {
            sendOrQueue(msgAtencaoEntrada(dist, taxa, sm.getJCount()));
            esp_task_wdt_reset();
            lastAlertMs = millis();
        }
        blynk.updateData(dist, cfg.distMax, taxa, proj);
        esp_task_wdt_reset();
        blynk.updateStatus(ATENCAO, boiaOkFlg, sensorOkFlg);
        esp_task_wdt_reset();
        thingspeak.send(dist, cfg.distMax);
        esp_task_wdt_reset();
        return;
    }
    if (next == RISCO) {
        sendOrQueue(msgRiscoEntrada(dist, taxa));
        esp_task_wdt_reset();
        lastAlertMs = millis();
        blynk.updateData(dist, cfg.distMax, taxa, proj);
        esp_task_wdt_reset();
        blynk.updateStatus(RISCO, boiaOkFlg, sensorOkFlg);
        esp_task_wdt_reset();
        thingspeak.send(dist, cfg.distMax);
        esp_task_wdt_reset();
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
            // N08 — falha tecnica do sensor: alerta apenas na transicao OK→FALHA
            if (sensorOkFlg) {
                sensorOkFlg = false;
                Serial.print("FALHA SENSOR: "); Serial.print(Sensors::getFalhasConsecutivas());
                Serial.println(" leituras invalidas consecutivas, boia ativa");
                sendOrQueue(msgFalhaSensor());
                esp_task_wdt_reset();
                blynk.updateStatus(sm.getState(), true, false);
            }
            // Alertas fisicos permanecem ativos; continua tentando no proximo ciclo
        }
        return;
    }

    // Caminho D: detectado apenas na entrada do monitoramento (estado STANDBY, antes da primeira escalada).
    // Boia ativa mas sensor reporta zona normal — sensor nao corresponde ao nivel da boia.
    // Exige sensorFalhaMax ciclos consecutivos de discordancia antes de declarar falha.
    {
        bool discordancia = boiaOkFlg && Sensors::boiaAtiva() && dist >= cfg.tWarn && sm.getState() == STANDBY;
        if (discordancia) {
            if (!sensorOkFlg) {
                // Falha ja declarada e sensor continua em zona normal: aguarda recuperacao pela boia.
                return;
            }
            caminhoD_cnt++;
            Serial.printf("Caminho D: discordancia %u/%u\n", caminhoD_cnt, cfg.sensorFalhaMax);
            if (caminhoD_cnt >= cfg.sensorFalhaMax) {
                sensorOkFlg = false;
                caminhoD_cnt = 0;
                float alturaEstimada = cfg.distMax - cfg.tWarn;
                Serial.println("FALHA SENSOR: sensor reporta normal mas boia esta ativa (Caminho D)");
                sendOrQueue(msgFalhaSensorCaminhoD(alturaEstimada));
                esp_task_wdt_reset();
                blynk.updateData(cfg.tWarn, cfg.distMax, 0, 0);
                blynk.updateStatus(ATENCAO, true, false);
                Actuators::setEstado(ATENCAO);
            }
            return;
        }
        caminhoD_cnt = 0;  // sensor confirmou — reseta contador
    }

    if (!sensorOkFlg) {
        // Recuperacao do Caminho D: sensor volta a reportar zona de ATENCAO/RISCO.
        sensorOkFlg    = true;
        dmodReportado  = false;
        Serial.println("sensor recuperado — retomando monitoramento (falha intermitente)");
        sendOrQueue("ℹ️ FALHA INTERMITENTE: Sensor ultrass. recuperou leitura. Monitoramento retomado.");
        esp_task_wdt_reset();
    }
    lastValidDist = dist;
    sm.addLeitura(dist, millis());

    SystemState prev = sm.getState();
    SystemState next = sm.update(dist, Sensors::boiaAtiva());
    float taxa = sm.calcularTaxa();

    handleTransicao(prev, next, dist, taxa);

    // Deteccao de nivel baixando (dentro do mesmo estado)
    if (taxa < 0.0f && sm.taxaAnterior >= 0.0f && !sm.nivelBaixandoReportado
            && (next == ATENCAO || next == RISCO)) {
        sm.nivelBaixandoReportado = true;
        sendOrQueue(msgNivelBaixando(dist, taxa));
        lastAlertMs = millis();
    }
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

    // Cooldown periodico em ATENCAO — suprime se ja reportou estabilizacao
    if (next == ATENCAO && prev == ATENCAO && !sm.estabilizacaoReportada) {
        unsigned long cdMs = (unsigned long)cfg.alertCdSec * 1000UL;
        if (millis() - lastAlertMs >= cdMs) {
            sendOrQueue(msgAtencaoStatus(dist, taxa));
            lastAlertMs = millis();
        }
    }

    // Painel Blynk: gate adaptativo por estado e delta de nivel.
    // ThingSpeak: rate-limit interno de 15s.
    float proj = (taxa > 0.0f) ? sm.projetarMinutos(dist, cfg.tCrit, taxa) : -1.0f;
    {
        unsigned long intervalo = (next == RISCO)   ? 20000UL :
                                  (next == ATENCAO)  ? 30000UL : 60000UL;
        float delta = (next == RISCO)   ? 1.0f :
                      (next == ATENCAO) ? 1.5f : 2.0f;

        float alturaAtual = constrain(cfg.distMax - dist, 0.0f, cfg.distMax);
        bool porTempo = (millis() - lastBlynkDataMs >= intervalo);
        bool porDelta = (lastBlynkDistSent >= 0.0f && fabsf(alturaAtual - lastBlynkDistSent) >= delta);

        if (porTempo || porDelta) {
            blynk.updateData(dist, cfg.distMax, taxa, proj);
            lastBlynkDataMs   = millis();
            lastBlynkDistSent = alturaAtual;
            esp_task_wdt_reset();
        }
    }
    thingspeak.send(dist, cfg.distMax);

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

    esp_task_wdt_init(30, true);  // 30s: SSL handshake + HTTPS pode levar 3-8s
    esp_task_wdt_add(NULL);
    attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE);

    Serial.print("boot="); Serial.print(cfg.bootCount);
    Serial.print(" | T_WARN="); Serial.print(cfg.tWarn, 1);
    Serial.print(" | T_CRIT="); Serial.print(cfg.tCrit, 1);
    Serial.print(" | HYST=");   Serial.println(cfg.hyst, 1);

    esp_sleep_wakeup_cause_t wakeCause = SleepManager::getWakeupCause();
    Serial.print("wakeCause="); Serial.println((int)wakeCause);

    // Self-test visual: apenas no primeiro boot/power-on (WAKEUP_UNDEFINED).
    // GPIO 12 (LED Amarelo, strapping pin) excluido — pisca espuriamente durante boot.
    // Testa apenas os pinos de status operacional: verde, vermelho, azul.
    if (wakeCause == ESP_SLEEP_WAKEUP_UNDEFINED) {
        const uint8_t leds[] = { GPIO_LED_VRD, GPIO_LED_VRM, GPIO_LED_AZL };
        for (uint8_t pin : leds) {
            digitalWrite(pin, HIGH);
            delay(150);
            esp_task_wdt_reset();
            digitalWrite(pin, LOW);
        }
        delay(200);
        esp_task_wdt_reset();
    }

    // N05 — wake por timer: health check
    if (wakeCause == ESP_SLEEP_WAKEUP_TIMER) {
        handleTimerWake();
        // Se retornou: HEALTH_MONITORAR ou HEALTH_BOIA_FALHA — WiFi ja gerenciado dentro de handleTimerWake()
        if (wifiOk) drainQueue();
        // Para HEALTH_BOIA_FALHA (boiaOkFlg=false): nao confirmar boia — sabemos que e suspeita.
        // Para HEALTH_MONITORAR: boia estava ativa no health check, confirmar antes de monitorar.
        if (boiaOkFlg && !confirmarBoiaAtiva()) {
            SleepManager::enterDeepSleep(cfg.sleepIntervalSec);
        }
        iniciarMonitoramento();
        return;
    }

    // N04 — wake por IRQ da boia (ext0) ou power-on (WAKEUP_UNDEFINED, self-test ja executado)
    if (!confirmarBoiaAtiva()) {
        // Boia inativa: entra em standby com timer curto (sleepIntervalSec, padrao 30s).
        // hcIntervalSec (300s) so e usado apos health checks confirmados.
        Serial.println("boia inativa — standby");
        SleepManager::enterDeepSleep(cfg.sleepIntervalSec);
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

    // Health check periodico em background (N07 simplificado: contador + WiFi retry)
    if (millis() - lastHealthMs >= (unsigned long)cfg.hcIntervalSec * 1000UL) {
        lastHealthMs = millis();
        cfg.healthCount++;
        saveCounters();
        Serial.println("health check em background");
        if (wifiOk) {
            blynk.updateStatus(sm.getState(), boiaOkFlg, sensorOkFlg);
        }
    }

    // Ciclo de leitura a cada CYCLE_INTERVAL_MS (N12)
    if (millis() - lastCycleMs >= CYCLE_INTERVAL_MS) {
        lastCycleMs = millis();
        monitoringCycle();
    }

    // Caminho D — relatorio unico ao entrar em modo degradado; nao repete enquanto nada muda
    if (!sensorOkFlg && boiaOkFlg && Sensors::boiaAtiva() && !dmodReportado) {
        dmodReportado = true;
        sendOrQueue("⚠️ [Modo degradado] Boia confirma presenca de agua. Sensor ultrass. sem leitura. Nivel nao quantificavel.");
        esp_task_wdt_reset();
        blynk.updateStatus(ATENCAO, boiaOkFlg, sensorOkFlg);
        esp_task_wdt_reset();
    }

    // Transicao B→C: boia desativou durante monitoramento ativo com sensor claramente em zona de perigo.
    // Exige sensorFalhaMax ciclos consecutivos confirmando a condicao para evitar falsos positivos de borda.
    // Se dist estiver na zona de transicao (>= tWarn - hyst), nao e falha — StateMachine ja trata isso.
    if (boiaOkFlg) {
        bool boiaAgora = Sensors::boiaAtiva();
        SystemState estadoAtual = sm.getState();
        bool emZonaDePerigo = (estadoAtual == RISCO) ||
                              (estadoAtual == ATENCAO && lastValidDist >= 0.0f &&
                               lastValidDist < cfg.tWarn - cfg.hyst);
        if (!boiaAgora && emZonaDePerigo) {
            boiaFalhaCnt++;
            Serial.printf("boia ausente em zona de perigo %u/%u\n", boiaFalhaCnt, cfg.boiaFalhaMax);
            if (boiaFalhaCnt >= cfg.boiaFalhaMax) {
                boiaOkFlg    = false;
                boiaFalhaCnt = 0;
                Serial.println("FALHA BOIA: boia desativou com sensor claramente em alerta — transicao Caminho B->C");
                sendOrQueue(msgFalhaBoia(lastValidDist < 0 ? cfg.tWarn : lastValidDist));
                esp_task_wdt_reset();
                blynk.updateStatus(estadoAtual, false, sensorOkFlg);
                esp_task_wdt_reset();
            }
        } else {
            boiaFalhaCnt = 0;  // boia ativa ou saiu da zona de perigo — reseta
        }
        boiaPrevAtiva = boiaAgora;
    }

    // Caminho C — detectar reativacao da boia e informar que ela continua ignorada (por spec)
    if (!boiaOkFlg) {
        bool boiaAgora = Sensors::boiaAtiva();
        if (boiaAgora && !boiaPrevAtiva) {
            Serial.println("Caminho C: boia reativou — continua ignorada por ser suspeita (sensor e o arbitro)");
            sendOrQueue("ℹ️ Boia reativou durante monitoramento de falha. Continuando com sensor como arbitro — boia permanece suspeita ate resetar.");
            esp_task_wdt_reset();
        }
        boiaPrevAtiva = boiaAgora;
    }

    // N17 — verificar condicao de saida ao fim de cada ciclo
    bool shouldExit = false;
    if (boiaOkFlg) {
        // Caminho B: boia desativa E sensor retorna a zona normal por 3 ciclos consecutivos.
        // Caminho D: sensor e suspeito — sai apenas pela boia, sem exigir estado NORMAL.
        bool normalEstavel = (!sensorOkFlg || sm.getState() == NORMAL);
        if (!Sensors::boiaAtiva() && normalEstavel) {
            normalConsec++;
        } else {
            normalConsec = 0;
        }
        if (normalConsec >= 3) shouldExit = true;
    } else {
        // Caminho C: boia e suspeita — saida comandada exclusivamente pelo sensor retornando a NORMAL.
        if (sm.getState() == NORMAL) shouldExit = true;
    }

    if (shouldExit) {
        Serial.println("condicao de saida atingida — encerrando monitoramento");
        float lastDist = Sensors::medirDistanciaFiltrada(1, 1);
        encerrarMonitoramento(lastDist < 0.0f ? 0.0f : lastDist);
        // never returns
    }

    delay(20);
}
