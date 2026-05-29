# flood-monitor — ESP32

Sistema de monitoramento e alerta de alagamentos baseado em ESP32 DevKit V1.
Detecta nível de água via sensor ultrassônico (HC-SR04 na maquete / JSN-SR04T no físico)
acionado por sensor boia, emite alertas físicos (LEDs + sirene) e remotos (Telegram),
e publica dados em painel operacional (Blynk) e histórico (ThingSpeak).

---

## Stack técnico

| Camada | Tecnologia |
|--------|-----------|
| Firmware | Arduino framework via PlatformIO |
| IDE | VS Code + PlatformIO extension |
| Microcontrolador | ESP32 DevKit V1 |
| Configuração persistente | `Preferences.h` (NVS interno do ESP32) |
| Alertas remotos | Telegram Bot API (`@AlertaAlagamentoBot`) |
| Painel operacional | Blynk HTTP API |
| Histórico | ThingSpeak REST API |
| Testes | PlatformIO env:native (C++ puro, sem hardware) |

---

## Estrutura do projeto

```
flood-monitor/
├── platformio.ini
├── src/
│   ├── main.cpp
│   ├── config/Config.h
│   ├── core/
│   │   ├── StateMachine.h / .cpp
│   │   ├── Sensors.h / .cpp
│   │   └── Actuators.h / .cpp
│   ├── connectivity/
│   │   ├── AlertQueue.h / .cpp
│   │   ├── TelegramClient.h / .cpp
│   │   ├── BlynkClient.h / .cpp
│   │   └── ThingSpeakClient.h / .cpp
│   ├── power/
│   │   ├── SleepManager.h / .cpp
│   │   └── HealthCheck.h / .cpp
│   └── isolated/
│       └── ultrassonico_isolado.cpp
├── test/
├── wokwi/
│   └── 01 a 06 — simulações de referência
└── docs/
```

---

## Tabela de pinos — ESP32 DevKit V1

> GPIO 0, 2 são strapping pins — evitar. GPIO 6–11 são reservados para flash SPI.

| GPIO | Componente | Função | Modo | Pull | Observação |
|------|-----------|--------|------|------|------------|
| 22 | HC-SR04 / JSN-SR04T — Trigger | Disparo do pulso ultrassônico | OUTPUT | — | Pulso de 10 µs via `digitalWrite` |
| 23 | HC-SR04 / JSN-SR04T — Echo | Retorno do eco | INPUT | — | Leitura via `pulseIn()` |
| 15 | Sensor boia | Detecção de nível | INPUT | PULLUP interno | LOW = boia ativa; RTC GPIO — suporta `ext0` wake |
| 4  | LED verde | Estado NORMAL | OUTPUT | — | Resistor 330 Ω em série |
| 5  | LED amarelo | Estado ATENÇÃO | OUTPUT | — | Resistor 330 Ω em série |
| 18 | LED vermelho + Módulo relé | Estado RISCO + Acionamento da sirene | OUTPUT | — | Compartilham pino via protoboard |
| 26 | LED azul | Status do sistema | OUTPUT | — | Resistor 330 Ω em série |

---

## Tabela de thresholds e configuração — Preferences (NVS)

> Namespace `flood-cfg`, schema v15. Bump `PREFS_SCHEMA` para forçar regravação dos defaults.
> Valores calibrados para maquete com HC-SR04 e `distMax=25cm`.

| Chave NVS | Descrição | Padrão | Unidade | Observação |
|-----------|-----------|:------:|---------|------------|
| `T_WARN` | Distância que ativa ATENÇÃO | `17.0` | cm | Boia ativa em ~16cm — 1cm de margem |
| `T_CRIT` | Distância que ativa RISCO | `11.0` | cm | ~14cm de água na maquete |
| `HYST` | Histerese nas transições de retorno | `0.5` | cm | Saída boia+sensor ≥ 16.5cm; sensor sozinho ≥ 17.5cm |
| `DEBOUNCE_MS` | Debounce do sensor boia | `200` | ms | Aumentar para 500ms se houver falsas leituras |
| `HC_INTERVAL` | Intervalo do health check periódico | `60` | s | Timer wake para verificação de saúde |
| `ALERT_CD` | Cooldown mínimo entre alertas Telegram | `60` | s | Para alertas periódicos em ATENÇÃO e RISCO |
| `SLEEP_INT` | Deep sleep após encerrar monitoramento | `30` | s | Ext0 acorda imediatamente se nível subir |
| `FALHA_MAX` | Ciclos inválidos consecutivos até reportar falha do sensor | `3` | ciclos | ~15s com CYCLE_INTERVAL=5s |
| `BOIA_MAX` | Ciclos consecutivos de boia ausente + sensor em alerta para declarar falha de boia | `6` | ciclos | ~30s com CYCLE_INTERVAL=5s |
| `LEIT_CICLO` | Medições por ciclo (N12) | `5` | — | Mediana das válidas |
| `LEIT_MIN` | Mínimo de leituras válidas para aceitar o ciclo | `3` | — | Deve ser ≤ LEIT_CICLO |
| `TG_TOKEN` | Token do bot Telegram | hardcoded default | — | Substituir para produção |
| `TG_CHAT_ID` | Chat ID do destinatário | hardcoded default | — | Obtido via `getUpdates` |
| `BLYNK_TOKEN` | Auth token do projeto Blynk | hardcoded default | — | Obtido no app Blynk |
| `TS_API_KEY` | Write API key do ThingSpeak | hardcoded default | — | Aba API Keys do canal |
| `TS_CHANNEL` | ID do canal ThingSpeak | hardcoded default | — | Número na URL do canal |
| `WIFI_SSID` | Nome da rede WiFi | hardcoded default | — | Rede 2.4GHz (ESP32 não suporta 5GHz) |
| `WIFI_PASS` | Senha da rede WiFi | hardcoded default | — | Substituir antes de gravar em campo |

### Zonas de estado (distância do sensor, distMax=25cm)

| Zona | Dist sensor | Água aprox. | Transição |
|------|:-----------:|:-----------:|-----------|
| Boia ativa (física) | ~16cm | ~9cm | — |
| Entra ATENÇÃO | < 17.0cm | > 8cm | imediata |
| Saída boia+sensor | ≥ 16.5cm | ≤ 8.5cm | boia inativa + sensor na zona de transição |
| Saída sensor sozinho | ≥ 17.5cm | ≤ 7.5cm | sem depender de boia |
| Entra RISCO | < 11.0cm | > 14cm | imediata |
| Saída RISCO | > 11.5cm | < 13.5cm | sensor sozinho |

---

## Caminhos operacionais resumidos

| Caminho | Condição de entrada | Saída |
|---------|--------------------|----|
| A | Timer wake, boia OFF, sensor normal | Deep sleep após notificar canais |
| B | Boia ativa (IRQ), sensor confirma ATENÇÃO | Boia OFF + sensor normal (3 ciclos) |
| B→C | Boia desativa durante monitoring com sensor em perigo (6 ciclos) | Continua como C |
| C | Timer wake, boia OFF, sensor em ATENÇÃO/RISCO | Sensor retorna NORMAL |
| D | Boia ativa (IRQ), sensor discorda (zona normal) | Boia desativa |

---

## Configuração inicial via script de setup

```cpp
#include <Preferences.h>
void setup() {
    Preferences prefs;
    prefs.begin("flood-cfg", false);
    prefs.putString("TG_TOKEN",    "SEU_TOKEN_AQUI");
    prefs.putString("TG_CHAT_ID",  "SEU_CHAT_ID");
    prefs.putString("WIFI_SSID",   "SUA_REDE");
    prefs.putString("WIFI_PASS",   "SUA_SENHA");
    prefs.end();
    Serial.println("NVS gravado com sucesso.");
}
void loop() {}
```

Após gravar, substituir pelo firmware principal. As credenciais persistem no NVS
entre gravações de firmware (a menos que o NVS seja explicitamente apagado com
`pio run -t erase` ou que o `PREFS_SCHEMA` seja incrementado).

---

## Glossário de siglas

| Sigla / Termo | Descrição no contexto do projeto |
|---------------|----------------------------------|
| NVS | Non-Volatile Storage — partição persistente do ESP32; acessado via `Preferences.h` |
| WDT | Watchdog Timer — reinicia o firmware se travar; configurado via `esp_task_wdt.h` |
| IRQ | Interrupt Request — acorda o ESP32 do deep sleep via borda no pino da boia (`ext0`) |
| ISR | Interrupt Service Routine — marcada `IRAM_ATTR`; seta `boiaFlag` e registra `boiaTick` |
| ADR | Architecture Decision Record — documenta decisões arquiteturais em `docs/` |
| `T_WARN` | Threshold Warning — distância (cm) abaixo da qual o sistema entra em ATENÇÃO |
| `T_CRIT` | Threshold Critical — distância (cm) abaixo da qual o sistema entra em RISCO |
| `HYST` | Histerese — margem adicionada ao threshold de retorno para evitar oscilação (ADR-003) |
| `BOIA_MAX` | Ciclos consecutivos para declarar falha de boia durante monitoramento ativo |
| `FALHA_MAX` | Ciclos inválidos consecutivos para declarar falha do sensor ultrassônico |
| Caminho B→C | Transição detectada no loop: boia desativa com sensor em zona de perigo |
| Deep Sleep | Modo de baixo consumo (~10µA); acordado por ext0 (boia) ou timer |
| JSN-SR04T | Sensor ultrassônico impermeável (IP67); protocolo idêntico ao HC-SR04 |
| HC-SR04 | Sensor ultrassônico usado na maquete de calibração |
| Blind Spot | Zona cega do sensor (~2cm); leituras abaixo descartadas |
| PlatformIO | Ambiente de desenvolvimento para sistemas embarcados |
| env:native | Ambiente PlatformIO que compila para o PC — permite testes unitários sem hardware |
