#pragma once
#include <Arduino.h>

// --- Pinout oficial (docs/README.md) ---
static constexpr uint8_t GPIO_TRIG    = 22;
static constexpr uint8_t GPIO_ECHO    = 23;
static constexpr uint8_t GPIO_BOIA    = 15;
static constexpr uint8_t GPIO_LED_VRD = 4;
static constexpr uint8_t GPIO_LED_AML = 5;
static constexpr uint8_t GPIO_LED_VRM = 18;  // LED vermelho + rele compartilham pino
static constexpr uint8_t GPIO_LED_AZL = 26;

// --- Sistema ---
static constexpr uint32_t SERIAL_BAUD     = 115200;
static constexpr char     PREFS_NS[]      = "flood-cfg";
static constexpr uint8_t  PREFS_SCHEMA    = 15;  // T_WARN=17.0, HYST=0.5, BOIA_MAX=6
static constexpr size_t   ALERT_QUEUE_MAX = 20;

// --- Sensor ultrass onico ---
static constexpr uint32_t ECHO_TIMEOUT_US   = 30000UL;
static constexpr uint32_t PULSE_GAP_US      = 60000UL;   // 60ms entre pulsos — evita eco cruzado
static constexpr float    BLIND_SPOT_CM     = 2.0f;
static constexpr uint32_t CYCLE_INTERVAL_MS = 5000UL;

// --- Janela deslizante para taxa (spec-canais-comunicacao.md) ---
static constexpr uint8_t JANELA_LEITURAS  = 12;
static constexpr float   TAXA_ESTAVEL     = 0.5f;   // cm/min — abaixo disso = estavel
static constexpr uint8_t LEITURAS_ESTAVEL = 5;      // ciclos consecutivos estaveis

// --- Defaults NVS ---
static constexpr float    DEFAULT_T_WARN           = 17.0f;  // boia ativa em ~16cm; T_WARN 1cm acima da boia
static constexpr float    DEFAULT_T_CRIT           = 11.0f;  // ~14cm de agua na maquete (distMax=25)
static constexpr float    DEFAULT_HYST             = 0.5f;   // saida boia+sensor >= 16.5cm; sensor sozinho >= 17.5cm
static constexpr float    DEFAULT_DIST_MAX         = 25.0f;
static constexpr uint32_t DEFAULT_DEBOUNCE_MS      = 200;
static constexpr uint32_t DEFAULT_HC_INTERVAL_S    = 60;    // 1 minuto entre health checks
static constexpr uint32_t DEFAULT_ALERT_CD_S       = 60;
static constexpr uint8_t  DEFAULT_SENSOR_FALHA_MAX = 3;
static constexpr uint8_t  DEFAULT_BOIA_FALHA_MAX   = 6;  // ciclos consecutivos para declarar falha de boia (~30s com 5s/ciclo)
static constexpr uint8_t  DEFAULT_LEITURAS_CICLO   = 5;
static constexpr uint8_t  DEFAULT_LEITURAS_MIN     = 3;
static constexpr uint32_t DEFAULT_SLEEP_INTERVAL_S = 30;

static constexpr char DEFAULT_BLYNK_TEMPLATE_ID[] = "TMPL2BF-VedMX";
static constexpr char DEFAULT_BLYNK_TEMPLATE_NAME[] = "Monitoramento do Alerta Alagamento";

enum SystemState { STANDBY, NORMAL, ATENCAO, RISCO };

struct PersistedConfig {
    float    tWarn            = DEFAULT_T_WARN;
    float    tCrit            = DEFAULT_T_CRIT;
    float    hyst             = DEFAULT_HYST;
    uint32_t debounceMs       = DEFAULT_DEBOUNCE_MS;
    uint32_t hcIntervalSec    = DEFAULT_HC_INTERVAL_S;
    uint32_t alertCdSec       = DEFAULT_ALERT_CD_S;
    uint8_t  sensorFalhaMax   = DEFAULT_SENSOR_FALHA_MAX;
    uint8_t  boiaFalhaMax     = DEFAULT_BOIA_FALHA_MAX;
    uint8_t  leiturasCiclo    = DEFAULT_LEITURAS_CICLO;
    uint8_t  leiturasMin      = DEFAULT_LEITURAS_MIN;
    uint32_t sleepIntervalSec = DEFAULT_SLEEP_INTERVAL_S;
    float    distMax          = DEFAULT_DIST_MAX;
    uint32_t bootCount        = 0;
    uint32_t healthCount      = 0;
    char tgToken[128]         = "8657303696:AAEH8z1SHdXRUjoR1eG9J7AQDrFbAZKLLTM";
    char tgChatId[32]         = "7021276298";
    char blynkToken[64]       = "qocCMWII4rxHW_4LHnmdUPr1fG8esWKH";
    char tsApiKey[32]         = "RW9K1SV7OCHCG6CO";
    char tsChannel[16]        = "3392176";
    char wifiSsid[64]         = "iPhone de Nicolas";
    char wifiPass[64]         = "Liso9445";
};
