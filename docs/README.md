# flood-monitor — ESP32

Sistema de monitoramento e alerta de alagamentos baseado em ESP32 DevKit V1.
Detecta nivel de agua via sensor ultrass^onico JSN-SR04T acionado por sensor boia,
emite alertas fisicos (LEDs + sirene) e remotos (Telegram), e publica dados em
painel operacional (Blynk) e historico (ThingSpeak).

---

## Stack tecnico

| Camada | Tecnologia |
|--------|-----------|
| Firmware | Arduino framework via PlatformIO |
| IDE | VS Code + PlatformIO extension |
| Microcontrolador | ESP32 DevKit V1 |
| Configuracao persistente | `Preferences.h` (NVS interno do ESP32) |
| Alertas remotos | Telegram Bot API (`@AlertaAlagamentoBot`) |
| Painel operacional | Blynk HTTP API |
| Historico | ThingSpeak REST API |
| Testes | PlatformIO env:native (C++ puro, sem hardware) |

---

## Estrutura do projeto

```
flood-monitor/
├── platformio.ini
├── sdkconfig.esp32doit-devkit-v1
├── src/
│   ├── main.cpp
│   ├── config/Config.h
│   ├── core/
│   │   ├── StateMachine.h / .cpp
│   │   ├── Sensors.h / .cpp
│   │   └── Actuators.h / .cpp
│   ├── connectivity/
│   │   ├── WiFiManager.h / .cpp
│   │   ├── AlertQueue.h / .cpp
│   │   ├── TelegramClient.h / .cpp
│   │   ├── BlynkClient.h / .cpp
│   │   └── ThingSpeakClient.h / .cpp
│   └── power/
│       ├── SleepManager.h / .cpp
│       └── HealthCheck.h / .cpp
├── test/
│   ├── test_state_machine/
│   ├── test_alert_queue/
│   └── test_sensors/
├── docs/
└── calibracao/
```

---

## Tabela de pinos — ESP32 DevKit V1

> GPIO 0, 2, 12 sao strapping pins — evitar. GPIO 6-11 sao reservados para flash SPI.

| GPIO | Componente | Funcao | Modo | Pull | Observacao |
|------|-----------|--------|------|------|------------|
| 4 | JSN-SR04T — Trigger | Disparo do pulso ultrass^onico | OUTPUT | — | Pulso de 10 us via `digitalWrite` |
| 5 | JSN-SR04T — Echo | Retorno do eco | INPUT | — | Leitura via `pulseIn()` |
| 13 | Sensor boia | Deteccao de nivel minimo | INPUT | PULLUP interno | LOW = boia ativa; configurado com `INPUT_PULLUP` |
| 14 | Sinal bomba d'agua | Contexto operacional | INPUT | PULLUP interno | Nao e gate do sistema — apenas contexto |
| 16 | LED verde | Estado NORMAL | OUTPUT | — | Resistor 330 ohm em serie |
| 17 | LED amarelo | Estado ATENCAO | OUTPUT | — | Resistor 330 ohm em serie |
| 18 | LED vermelho | Estado RISCO | OUTPUT | — | Resistor 330 ohm em serie |
| 19 | LED azul | Status do sistema | OUTPUT | — | Resistor 330 ohm em serie |
| 21 | Modulo rele | Acionamento da sirene | OUTPUT | — | Verificar logica do rele: ativo em HIGH ou LOW |

---

## Tabela de thresholds — Preferences (NVS)

> Armazenados via `Preferences.h`, namespace `flood-cfg`.
> Valores marcados `[a definir]` devem ser preenchidos apos calibracao fisica
> (ver `calibracao/registro-calibracao.csv`).

| Chave | Descricao | Padrao | Unidade | Como calibrar |
|-------|-----------|:------:|---------|---------------|
| `T_WARN` | Distancia que ativa ATENCAO | `19` | cm | Linha dist_T_WARN_cm do CSV de calibracao |
| `T_CRIT` | Distancia que ativa RISCO | `7` | cm | Linha dist_T_CRIT_cm do CSV de calibracao |
| `HYST` | Histerese nas transicoes de retorno | `3` | cm | Aumentar se houver oscilacao na fronteira |
| `DEBOUNCE_MS` | Debounce do sensor boia | `200` | ms | Aumentar para 500ms se houver falsas leituras |
| `HC_INTERVAL` | Intervalo do health check periodico | `300` | s | Reduzir para 60s em ambiente de alto risco |
| `ALERT_CD` | Cooldown minimo entre alertas Telegram | `60` | s | Minimo absoluto: sem rate limit agressivo no Telegram |
| `SLEEP_INTERVAL` | Intervalo de deep sleep sem boia | `30` | s | Balancear resposta x consumo |
| `BLYNK_TOKEN` | Auth token do projeto Blynk | `[a definir]` | — | Obtido no app Blynk ao criar o projeto |
| `TS_API_KEY` | Write API key do ThingSpeak | `[a definir]` | — | Aba API Keys do canal |
| `TS_CHANNEL` | ID do canal ThingSpeak | `[a definir]` | — | Numero na URL do canal |
| `TG_TOKEN` | Token do bot Telegram | `[a definir]` | — | Obtido via @BotFather |
| `TG_CHAT_ID` | Chat ID do destinatario | `[a definir]` | — | Obtido via `getUpdates` apos enviar mensagem ao bot |
| `WIFI_SSID` | Nome da rede WiFi | `[a definir]` | — | Rede 2.4GHz (ESP32 nao suporta 5GHz) |
| `WIFI_PASS` | Senha da rede WiFi | `[a definir]` | — | Nunca hardcoded no codigo-fonte |

---

## Configuracao inicial via script de setup

Antes do primeiro uso, gravar as credenciais no NVS via sketch de setup dedicado
(`src/setup_nvs.cpp` ou equivalente). Exemplo:

```cpp
#include <Preferences.h>
void setup() {
    Preferences prefs;
    prefs.begin("flood-cfg", false);
    prefs.putString("TG_TOKEN",    "SEU_TOKEN_AQUI");
    prefs.putString("TG_CHAT_ID",  "SEU_CHAT_ID");
    prefs.putString("WIFI_SSID",   "SUA_REDE");
    prefs.putString("WIFI_PASS",   "SUA_SENHA");
    // ... demais chaves
    prefs.end();
    Serial.println("NVS gravado com sucesso.");
}
void loop() {}
```

Apos gravar, substituir pelo firmware principal. As credenciais persistem no NVS
entre gravacoes de firmware (a menos que o NVS seja explicitamente apagado).

---

## Glossario de siglas

| Sigla / Termo | Nome completo | Descricao no contexto do projeto |
|---------------|---------------|----------------------------------|
| NVS | Non-Volatile Storage | Particao de armazenamento persistente do ESP32; sobrevive a reboots e queda de energia. Acessado via `Preferences.h` no Arduino framework |
| WDT | Watchdog Timer | Timer de seguranca que reinicia o firmware automaticamente caso ele trave. Configurado via `esp_task_wdt.h` mesmo no framework Arduino |
| IRQ | Interrupt Request | Interrupcao de hardware que acorda o ESP32 do deep sleep imediatamente ao detectar borda no pino da boia, via `attachInterrupt()` |
| GPIO | General Purpose Input/Output | Pinos de entrada/saida configurados via `pinMode()` e `digitalWrite()` / `digitalRead()` |
| ISR | Interrupt Service Routine | Funcao marcada com `IRAM_ATTR` executada na interrupcao do pino da boia; deve ser rapida e sem bloqueios |
| ADR | Architecture Decision Record | Documento que registra contexto, decisao e consequencias de uma escolha arquitetural |
| JSN-SR04T | — | Sensor ultrass^onico impermeavel (IP67); protocolo identico ao HC-SR04 (trigger/echo); blind spot de ~20-25 cm |
| HC-SR04 | — | Sensor ultrass^onico usado na simulacao Wokwi como substituto do JSN-SR04T |
| `T_WARN` | Threshold Warning | Distancia (cm) abaixo da qual o sistema entra em ATENCAO |
| `T_CRIT` | Threshold Critical | Distancia (cm) abaixo da qual o sistema entra em RISCO |
| H / Histerese | — | Margem adicionada ao threshold de retorno para evitar oscilacao entre estados (ver ADR-003) |
| Preferences | — | Biblioteca Arduino que encapsula o NVS do ESP32 com API chave-valor |
| CallMeBot | — | API nao oficial de WhatsApp descartada em favor do Telegram (ver ADR-005) |
| Telegram Bot API | — | API oficial do Telegram para envio de mensagens via HTTP POST; usada pelo `@AlertaAlagamentoBot` |
| @AlertaAlagamentoBot | — | Bot Telegram do projeto, criado via @BotFather, usado para alertas de nivel |
| Chat ID | — | Identificador numerico da conversa entre o usuario e o bot no Telegram |
| Blynk | — | Plataforma IoT com app mobile nativo; usada como painel operacional em tempo real (gauge, LED virtual, push notification) |
| ThingSpeak | — | Plataforma IoT da MathWorks para series temporais via REST; usada para historico de nivel e estado |
| HTTPClient | — | Biblioteca Arduino (`HTTPClient.h`) usada para requisicoes HTTP ao Telegram, Blynk e ThingSpeak |
| SSID | Service Set Identifier | Nome da rede WiFi; ESP32 suporta apenas redes 2.4 GHz |
| IRAM_ATTR | — | Atributo que forca a funcao a ser carregada na RAM interna do ESP32, necessario para ISRs |
| NA | Normalmente Aberto | Contato do sensor boia: circuito aberto em repouso, fechado quando ativado |
| Deep Sleep | — | Modo de baixo consumo do ESP32 (~10 uA); acordado por IRQ externo (boia) ou timer via `esp_sleep` |
| Rate Limit | — | Limitacao de frequencia de requisicoes de uma API; Telegram: 30 msg/s; ThingSpeak gratuito: 1 msg/15s |
| Blind Spot | — | Zona cega do sensor ultrass^onico (~20-25 cm); leituras abaixo desse valor sao invalidas e descartadas |
| PlatformIO | — | Ambiente de desenvolvimento para sistemas embarcados; usado com VS Code para compilar, gravar e testar |
| env:native | — | Ambiente PlatformIO que compila para o computador local, permitindo rodar testes unitarios sem hardware |
