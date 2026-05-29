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
static unsigned long lastDmodReportMs = 0;  // Caminho D: cooldown de relatorio periodico
static unsigned long lastBlynkMs      = 0;  // rate-limit Blynk (max 1 req/10s em steady-state)
static bool          wifiConnecting   = false;
static bool          boiaPrevAtiva    = false;  // detecta reativacao da boia no Caminho C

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
        prefs.putUChar("LEIT_CICLO",  cfg.leiturasCiclo);
        prefs.putUChar("LEIT_MIN",    cfg.leiturasMin);
        prefs.putULong("SLEEP_INT",   cfg.sleepIntervalSec);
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
            blynk.updateAll(ATENCAO, dist < 0 ? 0.0f : dist, 0, 0, wifiOk, false, true);
            esp_task_wdt_reset();
            thingspeak.send(dist < 0 ? 0.0f : dist, ATENCAO);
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
        blynk.updateAll(STANDBY, dist, 0, 0, wifiOk, true, false);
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
        blynk.updateAll(NORMAL, dist, 0.0f, 0.0f, wifiOk, true, true);
        esp_task_wdt_reset();
        thingspeak.send(dist, NORMAL);
        esp_task_wdt_reset();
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
    lastDmodReportMs = 0;
    lastBlynkMs      = millis();  // forca gap de 10s antes do primeiro update periodico
    boiaPrevAtiva    = Sensors::boiaAtiva();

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
    blynk.updateAll(STANDBY, lastDist < 0 ? 0 : lastDist, 0, 0, wifiOk, boiaOkFlg, sensorOkFlg);
    esp_task_wdt_reset();
    thingspeak.send(lastDist < 0 ? 0 : lastDist, NORMAL);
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
        sendOrQueue(msgRetornoNormal(dist));
        esp_task_wdt_reset();
        lastAlertMs = 0;
        blynk.updateAll(NORMAL, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
        lastBlynkMs = millis();
        esp_task_wdt_reset();
        thingspeak.send(dist, NORMAL);
        return;
    }
    if (next == ATENCAO && prev == RISCO) {
        sendOrQueue(msgRetornoAtencao(dist));
        esp_task_wdt_reset();
        lastAlertMs = millis();
        blynk.updateAll(ATENCAO, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
        lastBlynkMs = millis();
        esp_task_wdt_reset();
        thingspeak.send(dist, ATENCAO);
        return;
    }

    // Escalada — ignora cooldown
    if (next == ATENCAO) {
        sendOrQueue(msgAtencaoEntrada(dist, taxa, sm.getJCount()));
        esp_task_wdt_reset();
        lastAlertMs = millis();
        blynk.updateAll(ATENCAO, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
        lastBlynkMs = millis();
        esp_task_wdt_reset();
        thingspeak.send(dist, ATENCAO);
        return;
    }
    if (next == RISCO) {
        sendOrQueue(msgRiscoEntrada(dist, taxa));
        esp_task_wdt_reset();
        lastAlertMs = millis();
        blynk.updateAll(RISCO, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
        lastBlynkMs = millis();
        esp_task_wdt_reset();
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
            // N08 — falha tecnica do sensor: alerta apenas na transicao OK→FALHA
            if (sensorOkFlg) {
                sensorOkFlg = false;
                Serial.print("FALHA SENSOR: "); Serial.print(Sensors::getFalhasConsecutivas());
                Serial.println(" leituras invalidas consecutivas, boia ativa");
                sendOrQueue(msgFalhaSensor());
                esp_task_wdt_reset();
                blynk.updateAll(sm.getState(), -1, 0, 0, wifiOk, true, false);
            }
            // Alertas fisicos permanecem ativos; continua tentando no proximo ciclo
        }
        return;
    }

    // Caminho D: detectado apenas na entrada do monitoramento (estado STANDBY, antes da primeira escalada).
    // Boia ativa mas sensor reporta zona normal — sensor nao corresponde ao nível da boia.
    // Guardado por sm.getState()==STANDBY para nao disparar em falsos positivos durante Caminho B.
    if (boiaOkFlg && Sensors::boiaAtiva() && dist >= cfg.tWarn && sm.getState() == STANDBY) {
        if (sensorOkFlg) {
            sensorOkFlg = false;
            Serial.println("FALHA SENSOR: sensor reporta normal mas boia esta ativa (Caminho D)");
            sendOrQueue(msgFalhaSensor());
            esp_task_wdt_reset();
            blynk.updateAll(ATENCAO, dist, 0, 0, wifiOk, true, false);
            Actuators::setEstado(ATENCAO);
        }
        return; // Interrompe ciclo; StateMachine nao avanca — sensor nao e confiavel
    }

    if (!sensorOkFlg) {
        // Recuperacao do Caminho D: sensor volta a reportar zona de ATENCAO/RISCO.
        // Registrar como falha intermitente conforme spec.
        sensorOkFlg = true;
        Serial.println("sensor recuperado — retomando monitoramento (falha intermitente)");
        sendOrQueue("ℹ️ FALHA INTERMITENTE: Sensor ultrass. recuperou leitura. Monitoramento retomado.");
        esp_task_wdt_reset();
    }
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

    // Painel Blynk: rate-limitado a 1 req/10s (plano gratuito limita ~1 req/s;
    // atualizacoes imediatas em transicoes de estado acontecem em handleTransicao).
    // ThingSpeak: rate-limit interno de 15s.
    float proj = (taxa > 0.0f) ? sm.projetarMinutos(dist, cfg.tCrit, taxa) : -1.0f;
    if (millis() - lastBlynkMs >= 10000UL) {
        blynk.updateAll(next, dist, taxa, proj, wifiOk, boiaOkFlg, sensorOkFlg);
        lastBlynkMs = millis();
        esp_task_wdt_reset();
    }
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
        // Reutiliza o slot do lastBlynkMs para nao adicionar chamada extra ao Blynk
        if (wifiOk && millis() - lastBlynkMs >= 10000UL) {
            blynk.updateAll(sm.getState(), -1, 0, 0, true, boiaOkFlg, sensorOkFlg);
            lastBlynkMs = millis();
        }
    }

    // Ciclo de leitura a cada CYCLE_INTERVAL_MS (N12)
    if (millis() - lastCycleMs >= CYCLE_INTERVAL_MS) {
        lastCycleMs = millis();
        monitoringCycle();
    }

    // Caminho D — relatorio periodico de ATENCAO enquanto em modo degradado (spec: "reporta periodicamente")
    if (!sensorOkFlg && boiaOkFlg && Sensors::boiaAtiva()) {
        unsigned long cdMs = (unsigned long)cfg.alertCdSec * 1000UL;
        if (millis() - lastDmodReportMs >= cdMs) {
            lastDmodReportMs = millis();
            sendOrQueue("⚠️ [Modo degradado] Boia confirma presenca de agua. Sensor ultrass. sem leitura. Nivel nao quantificavel.");
            esp_task_wdt_reset();
            blynk.updateAll(ATENCAO, 0, 0, 0, wifiOk, boiaOkFlg, sensorOkFlg);
            esp_task_wdt_reset();
        }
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
        // Caminho B: boia desativa E sensor retorna a zona normal (spec: ambas as condicoes).
        // Caminho D: sensor e suspeito — sai apenas pela boia, sem exigir estado NORMAL.
        if (!Sensors::boiaAtiva() && (!sensorOkFlg || sm.getState() == NORMAL)) shouldExit = true;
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
