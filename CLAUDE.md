# CLAUDE.md — flood-monitor ESP32

Arquivo de contexto para o Claude Code. Leia antes de qualquer tarefa.

---

## O que é esse projeto

Sistema de monitoramento e alerta de alagamentos baseado em ESP32 DevKit V1.
Detecta nivel de agua via sensor ultrass onico (HC-SR04 na maquete, JSN-SR04T no fisico),
emite alertas fisicos (LEDs + sirene via rele) e remotos (Telegram Bot API),
e publica dados em painel operacional (Blynk) e historico (ThingSpeak).

**Contexto academico:** maquete conceitual para projeto Mack Robotico.
Os thresholds atuais (T_WARN=19cm, T_CRIT=7cm) foram calibrados com HC-SR04.
Na instalacao fisica com JSN-SR04T os valores serao recalibrados.

---

## Stack

| Camada | Tecnologia |
|--------|-----------|
| Firmware | Arduino framework via PlatformIO |
| IDE | VS Code + PlatformIO extension |
| MCU | ESP32 DevKit V1 |
| Configuracao | `Preferences.h` (NVS) |
| Alertas remotos | Telegram Bot API (`@AlertaAlagamentoBot`) |
| Painel operacional | Blynk HTTP API |
| Historico | ThingSpeak REST API |
| Testes | PlatformIO env:native |

---

## Decisoes arquiteturais — resumo dos ADRs

Todos os ADRs completos estao em `docs/`. Resumo das decisoes tomadas:

**ADR-001:** Wake por GPIO IRQ (`ext0`) no pino da boia, nao polling.
Polling por timer apenas para health check periodico (`HC_INTERVAL`).

**ADR-002:** Blynk = painel em tempo real. ThingSpeak = historico de serie temporal.
Ambos via `HTTPClient.h` sem bibliotecas proprietarias.

**ADR-003:** Histerese simetrica nas transicoes de *retorno* (desescalada).
Escalada e sempre imediata. Formula: `dist > T_xxx + HYST` para retornar.

**ADR-004:** Arduino framework (`framework = arduino`), nao ESP-IDF puro.
Headers ESP-IDF usados diretamente quando necessario (`esp_sleep.h`, `esp_task_wdt.h`).

**ADR-005:** Telegram Bot API, nao CallMeBot. API oficial, rate limit 30msg/s,
token e chat_id no NVS.

---

## Fluxo operacional — pontos criticos

Documentacao completa em `docs/diagrama-operacional.md` e `docs/nodes-descricao.md`.

**Logica da boia:**
- Boia ativa via IRQ = unico gatilho para entrar em monitoramento ativo.
- Durante o monitoramento, quem define o estado (NORMAL/ATENCAO/RISCO) e
  exclusivamente o sensor ultrass onico vs T_WARN e T_CRIT.
- A boia NAO participa da logica de estado — apenas de entrada e saida do loop.
- N17 verifica a boia ao fim de cada ciclo: se inativa, volta ao deep sleep.

**Deteccao de falhas de sensor (dois casos):**
1. Health check (timer wake): `dist < T_WARN` e boia inativa → falha da boia.
2. Monitoramento ativo: boia ativa mas sensor retorna `SENSOR_FALHA_MAX` ciclos
   invalidos consecutivos → falha do sensor ultrass onico.
   Alertas fisicos permanecem ativos (boia confirma que ha agua).

**Filtragem de ruido no N12:**
- 5 medicoes por ciclo, mediana das validas (minimo 3).
- Leituras invalidas isoladas sao descartadas silenciosamente.
- Somente `SENSOR_FALHA_MAX` ciclos invalidos consecutivos disparam N08.

**Cooldown de alertas Telegram:**
- Escalada (ATENCAO→RISCO) ignora cooldown restante e envia imediatamente.
- Cooldown reinicia a partir do envio da escalada.
- Em RISCO persistente: repete alerta a cada `ALERT_CD` segundos.

**WiFi:**
- `WiFi.begin()` uma unica vez com credenciais; `WiFi.reconnect()` nas retentativas.
- Sem WiFi: modo local — LEDs e sirene funcionam, alertas vao para `AlertQueue` (RAM).
- AlertQueue: fila circular, max 20 entradas, drenada ao reconectar (1s entre msgs).

---

## Thresholds e configuracao (NVS)

Chaves gravadas via `Preferences`, namespace `flood-cfg` (schema v6):

| Chave NVS | Campo `PersistedConfig` | Padrao | Unidade | Observacao |
|-----------|------------------------|:------:|---------|------------|
| `T_WARN` | `tWarn` | 19 | cm | Calibrado com HC-SR04 — maquete |
| `T_CRIT` | `tCrit` | 7 | cm | Calibrado com HC-SR04 — maquete |
| `HYST` | `hyst` | 3 | cm | Histerese de retorno |
| `DEBOUNCE_MS` | `debounceMs` | 200 | ms | Debounce da boia |
| `HC_INTERVAL` | `hcIntervalSec` | 60 | s | Intervalo do health check (timer wake) |
| `ALERT_CD` | `alertCdSec` | 60 | s | Cooldown entre alertas Telegram |
| `SLEEP_INT` | `sleepIntervalSec` | 30 | s | Sleep apos encerrar monitoramento ou boia inativa |
| `FALHA_MAX` | `sensorFalhaMax` | 3 | ciclos | Falhas consecutivas ate reportar falha |
| `LEIT_CICLO` | `leiturasCiclo` | 5 | — | Medicoes por ciclo no N12 |
| `LEIT_MIN` | `leiturasMin` | 3 | — | Minimo validas para aceitar ciclo |
| `TG_TOKEN` | `tgToken` | NVS | — | Token do bot Telegram |
| `TG_CHAT_ID` | `tgChatId` | NVS | — | Chat ID do destinatario |
| `BLYNK_TOKEN` | `blynkToken` | NVS | — | Auth token Blynk |
| `TS_API_KEY` | `tsApiKey` | NVS | — | Write API key ThingSpeak |
| `TS_CHANNEL` | `tsChannel` | NVS | — | ID do canal ThingSpeak |
| `WIFI_SSID` | `wifiSsid` | NVS | — | Apenas redes 2.4GHz |
| `WIFI_PASS` | `wifiPass` | NVS | — | Senha WiFi |

> Os campos de credencial (`tgToken`, `tgChatId`, `blynkToken`, `tsApiKey`, `tsChannel`,
> `wifiSsid`, `wifiPass`) possuem valores default hardcoded em `Config.h` para uso em
> ambiente de desenvolvimento. Em producao, gravar via sketch de setup ou substituir
> os defaults antes de compilar.

---

## Pinagem — ESP32 DevKit V1

| GPIO | Componente | Funcao | Modo |
|------|-----------|--------|------|
| 22 | HC-SR04 / JSN-SR04T — Trig | Disparo ultrass onico | OUTPUT |
| 23 | HC-SR04 / JSN-SR04T — Echo | Retorno eco | INPUT |
| 15 | Sensor boia | Deteccao de nivel | INPUT_PULLUP (LOW = ativo) |
| 4  | LED verde | Estado NORMAL | OUTPUT |
| 5  | LED amarelo | Estado ATENCAO | OUTPUT |
| 18 | LED vermelho + Rele | Estado RISCO + Sirene | OUTPUT (compartilham pino via protoboard) |
| 26 | LED azul | Status sistema | OUTPUT |

---

## Estrutura do firmware (implementado)

```
src/
  main.cpp                            — setup/loop, ISR, WiFi, ciclo de monitoramento
  config/Config.h                     — GPIOs, constantes, defaults NVS, enum SystemState, PersistedConfig
  core/
    Sensors.h / Sensors.cpp           — medirDistanciaFiltrada(), boiaAtiva(), contagem de falhas
    StateMachine.h / StateMachine.cpp — update(), addLeitura(), calcularTaxa(), projetarMinutos()
    Actuators.h / Actuators.cpp       — setEstado(), setAzulFixo(), tickAzul(), apagaTudo()
  connectivity/
    AlertQueue.h / AlertQueue.cpp     — fila circular RAM (max 20), push/pop
    TelegramClient.h / .cpp           — sendMessage() via HTTPS POST
    BlynkClient.h / .cpp              — updateAll() via HTTPS GET (V0-V8)
    ThingSpeakClient.h / .cpp         — send() via HTTPS GET (field1/field2, rate-limit 15s)
  power/
    SleepManager.h / SleepManager.cpp — enterDeepSleep() com ext0 + timer
    HealthCheck.h / HealthCheck.cpp   — run(): dist x boia → HEALTH_OK/MONITORAR/BOIA_FALHA/SENSOR_FALHA
  isolated/
    ultrassonico_isolado.cpp          — sketch isolado para teste do sensor (env:ultrassonico-isolado)
```

Simulacoes Wokwi em `wokwi/01` a `wokwi/06` — referencia historica de comportamento.
Testes unitarios em `test/` — diretorio criado, implementacao pendente.

---

## Canais de comunicacao — resumo

Documentacao completa em `docs/spec-canais-comunicacao.md`.

**ThingSpeak:**
- `field1` = altura da agua em cm (`DIST_MAX - dist_cm`) — apenas historico de nivel
- Envia a cada 15s

**Blynk — pinos virtuais (5 pinos):**
- `V0` Gauge altura da agua (cm), `V2` Gauge risco (0/50/100)
- `V4` Label direcional (taxa + projecao), `V7` LED saude boia, `V8` LED saude sensor
- Grupo dados (V0, V4): heartbeat adaptativo por estado + send-on-change
- Grupo status (V2, V7, V8): event-driven, so envia quando muda

**Telegram — logica de mensagens:**
- Janela deslizante: 12 leituras x 500ms = 6s de historico
- Calcula taxa (cm/min) e projeta tempo ate proximo threshold
- Mensagens distintas para: entrada no estado, estabilizacao, nivel baixando,
  risco crescente, retorno entre estados e tudo certo
- Flags `estabilizacaoReportada` e `nivelBaixandoReportado` evitam repeticao
  de mensagens de evento dentro do mesmo estado

- Credenciais NUNCA no codigo-fonte — sempre NVS via `Preferences`.
- Sem bibliotecas Blynk ou ThingSpeak proprietarias — usar `HTTPClient.h` direto.
- ISRs sempre com `IRAM_ATTR`.
- `esp_task_wdt_reset()` obrigatorio em qualquer `delay()` longo.
- Testes unitarios em `env:native` — logica pura sem dependencia de hardware.
- Valores configurados via `Preferences` — nao hardcodar thresholds no codigo.