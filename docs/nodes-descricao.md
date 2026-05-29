# Descricao detalhada dos nos do diagrama operacional

**Framework:** Arduino via PlatformIO
**Alertas:** Telegram Bot API (`@AlertaAlagamentoBot`)
**IDs:** N01 a N17

---

## N01 - Inicio

Ponto de entrada do firmware. Ocorre em dois casos: primeiro boot apos gravacao do
firmware, ou qualquer reboot subsequente (queda de energia, WDT timeout, fim do ciclo
de deep sleep). No Arduino com ESP32, o ESP-IDF executa inicializacoes internas antes
de chamar `setup()`. Nao ha persistencia de variaveis em RAM entre reboots — toda
informacao que precisa sobreviver e lida das `Preferences` (NVS).

---

## N02 - Inicializacao

Executado na funcao `setup()`. Sequencia:

1. `pinMode(GPIO_LED_AML, OUTPUT)` + `digitalWrite(GPIO_LED_AML, LOW)` — GPIO 5 (LED
   amarelo) configurado antes de qualquer outra operacao para evitar nivel flutuante.
2. `Serial.begin(115200)` — canal de diagnostico.
3. `Actuators::init()` e `Sensors::init()` — configura todos os GPIOs de atuadores e
   sensores, garante estado inicial (todos LEDs LOW, TRIG LOW).
4. `loadConfig()` — abre namespace NVS `flood-cfg`, verifica `schema` (v6). Se a
   versao for diferente, regrava todos os defaults (incluindo credenciais hardcoded em
   `Config.h`). Carrega todos os campos de `PersistedConfig` do NVS.
5. Incrementa `bootCount` e persiste via `saveCounters()`.
6. `telegram.configure()`, `blynk.configure()`, `thingspeak.configure()` — inicializa
   clientes de conectividade com credenciais carregadas do NVS.
7. `esp_task_wdt_add(NULL)` — registra a task corrente no WDT do framework Arduino.
8. `attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE)` — ISR
   marcada `IRAM_ATTR`; apenas seta `boiaFlag=true` e registra `boiaTick=millis()`.
9. Self-test visual apenas em power-on (`WAKEUP_UNDEFINED`): pisca VRD, VRM, AZL
   em sequencia (150ms cada). GPIO 5 (LED amarelo) excluido — strapping pin.

---

## N04 - Wake por IRQ da boia

O ESP32 acorda do deep sleep porque o pino GPIO_BOIA foi para nivel LOW, indicando
que a boia foi levantada pela agua. O wake e detectado via `esp_sleep_get_wakeup_cause()`
que retorna `ESP_SLEEP_WAKEUP_EXT0`. Latencia tipica de 1-5ms apos a borda de descida.

A ISR `onBoiaISR` e declarada com `IRAM_ATTR` para ser carregada na SRAM interna do
ESP32, garantindo execucao correta durante a interrupcao:

```cpp
void IRAM_ATTR onBoiaISR() {
    boiaTick = millis();
    boiaFlag = true;
}
```

O health check (N07) nao e executado nesse caminho — o sistema vai direto para N06.

---

## N05 - Wake por timer periodico

O ESP32 acorda porque o timer configurado via `esp_sleep_enable_timer_wakeup` expirou.
O intervalo e `HC_INTERVAL` segundos (padrao 60s, configuravel via `Preferences`).

Esse wake nao indica evento fisico. Seu unico proposito e executar o health check (N07)
para verificar se o sistema continua operacional. Apos o health check com resultado OK,
o sistema retorna ao deep sleep sem iniciar monitoramento.

---

## N06 - Debounce / Confirmar boia

Filtro por software para eliminar falsas leituras da boia. Implementado como:

```cpp
static bool confirmarBoiaAtiva() {
    delay(cfg.debounceMs);
    esp_task_wdt_reset();
    return Sensors::boiaAtiva();  // digitalRead(GPIO_BOIA) == LOW
}
```

Aguarda `DEBOUNCE_MS` (padrao 200ms) e le o estado atual do pino. Se ainda LOW, boia
confirmada — segue para N09/monitoramento. Se voltou para HIGH, trata como ruido e
entra em deep sleep com `sleepIntervalSec` (30s). Valor ajustavel via `Preferences`.

---

## N07 - Health Check

Wake por timer — executado em `handleTimerWake()` (`main.cpp`). Sequencia:

1. Incrementa `healthCount` e persiste no NVS.
2. `connectWifi()` (bloqueante, 3 tentativas x 5s) + drena `AlertQueue` se conectou.
3. `HealthCheck::run(cfg, dist)` — mede distancia filtrada e le estado da boia.

Logica de cruzamento em `HealthCheck::run()`:

```cpp
if (distOut < 0.0f)             return HEALTH_SENSOR_FALHA;  // sem leitura valida
if (dist < T_WARN && !boia)     return HEALTH_BOIA_FALHA;    // agua subiu, boia nao acionou
if (dist < T_WARN &&  boia)     return HEALTH_MONITORAR;     // boia ativa, IRQ foi perdido
return HEALTH_OK;
```

| Resultado | Acao em `handleTimerWake()` |
|-----------|----------------------------|
| `HEALTH_OK` | LED verde + LED azul breve; atualiza Blynk/ThingSpeak; entra em deep sleep |
| `HEALTH_SENSOR_FALHA` | Envia alerta Telegram; 3 piscadas longas no LED azul; entra em deep sleep |
| `HEALTH_BOIA_FALHA` | Seta `boiaOkFlg=false`; alerta Telegram; atualiza Blynk; **cai no monitoramento** (nao dorme) |
| `HEALTH_MONITORAR` | Boia estava ativa — confirma boia via N06; inicia monitoramento |

Para `HEALTH_BOIA_FALHA` o sistema inicia monitoramento usando o sensor ultrass onico
como arbitro, sem exigir confirmacao da boia (suspeita).

---

## N08a — Health: Falha de Boia

Detectado em `handleTimerWake()` quando `HealthCheck::run()` retorna `HEALTH_BOIA_FALHA`
(dist < T_WARN, boia inativa no timer wake). Indica que a agua subiu o suficiente para
cruzar T_WARN mas a boia nao acionou o IRQ — boia presa, desconectada ou com defeito.

Acoes:
- Seta `boiaOkFlg = false` globalmente.
- Alerta Telegram: `"⚠️ AVISO TECNICO: Nivel em Xcm mas sensor boia nao acionou. Verificar boia."`
- Atualiza Blynk (`updateAll(ATENCAO, dist, 0, 0, wifiOk, false, true)`) e ThingSpeak.
- **Nao entra em deep sleep** — inicia monitoramento usando o sensor ultrass onico como
  arbitro, ignorando a boia (suspeita).

---

## N08b — Health: Falha de Sensor

Detectado em `handleTimerWake()` quando `HealthCheck::run()` retorna `HEALTH_SENSOR_FALHA`
(sensor nao retornou leitura valida durante o health check).

Acoes:
- Envia alerta Telegram de falha tecnica do sensor.
- Atualiza Blynk com estado STANDBY.
- 3 piscadas longas no LED azul (300ms ON / 200ms OFF).
- Entra em deep sleep (`hcIntervalSec`). `sensorOkFlg` global NAO alterado — RAM
  sera resetada pelo deep sleep de qualquer forma.

---

## N08c — Loop: Falha de Sensor

Detectado em `monitoringCycle()` durante monitoramento ativo quando
`Sensors::getFalhasConsecutivas() >= sensorFalhaMax` (padrao 3 ciclos invalidos
consecutivos com boia ativa).

Duas sub-situacoes:

**Ciclos invalidos (`dist < 0`):**
- Seta `sensorOkFlg = false` (apenas na transicao OK → FALHA).
- Alerta Telegram: sensor sem leitura valida, boia confirma agua.
- Atualiza Blynk com `sensorOk=false`.
- Alertas fisicos permanecem ativos (boia confirma presenca de agua).
- LED azul muda para padrao "3 piscadas rapidas" via `maintainBlueLed()`.
- Sistema continua tentando medir a cada ciclo (nao dorme).
- Ao recuperar leitura valida: seta `sensorOkFlg = true`, envia aviso de falha
  intermitente, retoma monitoramento normal.

**Boia ativa mas dist >= T_WARN (Caminho D):**
- Detectado apenas no estado STANDBY (antes da primeira escalada).
- Indica que sensor reporta zona normal mas boia esta ativa — sensor suspeito.
- Seta `sensorOkFlg = false`, ativa LED amarelo, alerta Telegram.
- Interrupcao do ciclo: StateMachine nao avanca enquanto sensor for suspeito.
- Loop periodico envia alerta a cada `alertCdSec` enquanto modo degradado persistir.

Em ambos os casos, N17 avalia saida com logica de Caminho D (apenas boia comanda saida).

---

## N09 - Verificacao WiFi

Ponto de decisao na entrada do monitoramento (wake por IRQ ou health check que detectou
HEALTH_MONITORAR). Tenta conexao WiFi via `connectWifi()`:

```cpp
WiFi.mode(WIFI_STA);
WiFi.begin(ssid, pass);
for (uint8_t attempt = 1; attempt <= 3; attempt++) {
    // aguarda ate 5s por tentativa, piscando LED azul, chamando esp_task_wdt_reset()
    if (WL_CONNECTED) { wifiOk = true; return true; }
    if (attempt < 3) WiFi.reconnect();
}
wifiOk = false;  // modo local
```

3 tentativas x 5s = 15s maximos. Se conectar, drena `AlertQueue` antes de iniciar
monitoramento. Se nao conectar, segue em modo local (LEDs e sirene funcionam normalmente).

Reconexao nao bloqueante durante o monitoramento: `tryReconnectWifi()` e chamada a
cada iteracao do `loop()`, com gate de 30s entre tentativas e timeout de 10s por
tentativa. Ao reconectar, drena a fila automaticamente.

---

## N10 - Entrada no monitoramento

Executado uma unica vez em `iniciarMonitoramento()` independente de WiFi disponivel:

- `sm.configure(tWarn, tCrit, hyst)` — configura thresholds da StateMachine.
- `Actuators::setEstado(ATENCAO)` — acende LED amarelo imediatamente (spec: Caminhos
  B, C e D exigem LED amarelo fixo ao entrar no monitoramento, antes da primeira leitura).
- Inicializa timers internos (`lastAlertMs`, `lastHealthMs`, `lastCycleMs`, etc.).
- **Nao envia mensagem Telegram** de "monitoramento iniciado" — a primeira transicao
  de estado (STANDBY → ATENCAO ou RISCO) ja notifica com o nivel real, evitando
  mensagem duplicada.
- Blynk e ThingSpeak sao atualizados apenas na primeira transicao real via
  `handleTransicao()`.

---

## N11 - Modo local

Monitoramento ativo sem WiFi disponivel. Nao e um no separado — e o mesmo fluxo de
monitoramento com `wifiOk=false`.

O que funciona: leitura do ultrassonico, todos os LEDs, sirene via rele, log Serial.
O que nao funciona: envio imediato ao Telegram, Blynk, ThingSpeak.

Alertas sao enfileirados em `AlertQueue` (fila circular em RAM, max 20 entradas).
Ao reconectar, `drainQueue()` envia os alertas pendentes com prefixo `[T+Xs]`
indicando quando o evento ocorreu, com 1s entre mensagens (WDT reset a cada envio).

---

## N12 - Leitura do sensor ultrassonico

Nucleo do loop de monitoramento. Nao executa uma unica medicao — executa um conjunto
de `LEITURAS_POR_CICLO` (padrao 5) medicoes por ciclo, filtra ruido e retorna a
mediana das leituras validas.

**Filtragem de ruido:**

```cpp
#define LEITURAS_POR_CICLO       5
#define LEITURAS_VALIDAS_MIN     3   // minimo para aceitar o ciclo
#define SENSOR_FALHA_MAX         3   // ciclos consecutivos invalidos ate declarar falha

static int falhasConsecutivas = 0;   // persiste entre ciclos do loop

float medirDistanciaFiltrada() {
    float leituras[LEITURAS_POR_CICLO];
    int validas = 0;

    for (int i = 0; i < LEITURAS_POR_CICLO; i++) {
        digitalWrite(GPIO_TRIG, LOW);  delayMicroseconds(2);
        digitalWrite(GPIO_TRIG, HIGH); delayMicroseconds(10);
        digitalWrite(GPIO_TRIG, LOW);
        long dur = pulseIn(GPIO_ECHO, HIGH, 30000);
        float dist = (dur * 0.0343f) / 2.0f;

        if (dur > 0 && dist >= BLIND_SPOT_CM) {
            leituras[validas++] = dist;
        }
        delayMicroseconds(60000); // 60ms entre pulsos — evita eco cruzado
        esp_task_wdt_reset();
    }

    if (validas < LEITURAS_VALIDAS_MIN) {
        return -1.0f; // sinal de leitura invalida
    }

    // ordenar e retornar mediana das leituras validas
    for (int i = 0; i < validas - 1; i++)
        for (int j = i + 1; j < validas; j++)
            if (leituras[j] < leituras[i]) { float t = leituras[i]; leituras[i] = leituras[j]; leituras[j] = t; }

    falhasConsecutivas = 0; // ciclo valido — zera contador
    return leituras[validas / 2];
}
```

**Logica de falha consecutiva:**

Se `medirDistanciaFiltrada()` retornar `-1.0f`:

```cpp
float dist = medirDistanciaFiltrada();

if (dist < 0) {
    falhasConsecutivas++;
    if (falhasConsecutivas >= SENSOR_FALHA_MAX) {
        // boia ainda ativa — ha agua, sensor e que falhou
        // vai para N08 (falha tecnica do sensor)
        // alertas fisicos permanecem ativos
        reportarFalhaSensor();
    }
    // aguarda proximo ciclo sem atualizar StateMachine
    return;
}

falhasConsecutivas = 0;
sm.update(dist); // N13
```

Leituras invalidas isoladas (ruido pontual) sao silenciosamente descartadas.
Somente `SENSOR_FALHA_MAX` falhas **consecutivas** disparam o alerta de falha.
O contador zera imediatamente quando uma leitura valida retornar.

**Janela deslizante para calculo de taxa:**

Alem da filtragem de ruido, cada leitura valida e inserida em uma janela circular
de `JANELA_LEITURAS` (12) entradas com timestamp. Essa janela alimenta o calculo
de taxa e projecao usado pelas mensagens Telegram (ver `spec-canais-comunicacao.md`).

```cpp
janela[jIdx] = { dist, millis() };
jIdx = (jIdx + 1) % JANELA_LEITURAS;
if (jCount < JANELA_LEITURAS) jCount++;
```

A janela so e populada com leituras validas — leituras descartadas pelo filtro
de ruido nao entram na janela e nao avancam o indice.

| Chave | Descricao | Padrao |
|-------|-----------|:------:|
| `LEITURAS_CICLO` | Medicoes por ciclo | `5` |
| `LEITURAS_MIN` | Minimo validas para aceitar | `3` |
| `SENSOR_FALHA_MAX` | Ciclos invalidos ate falha | `3` |

---

## N13 - Comparacao com thresholds

Ponto de decisao implementado em `StateMachine::update(float dist_cm)`. Recebe
a distancia ja filtrada e validada pelo N12 — nunca recebe valores negativos
nem leituras abaixo do blind spot.

Neste ponto o sistema esta em monitoramento ativo — a boia ja acionou o IRQ.
A logica de estado e baseada exclusivamente na distancia medida:

```
dist < T_CRIT             →  RISCO
dist < T_WARN             →  ATENCAO
dist >= T_WARN            →  NORMAL
```

A boia nao participa da decisao de estado aqui — seu papel ja foi cumprido ao
acionar o IRQ de wake. O N17 usa a boia para decidir quando *encerrar* o
monitoramento, nao para definir o estado durante ele.

Aplica histerese nas transicoes de retorno (ver ADR-003). Retorna o novo estado.
O `main.cpp` compara o retorno com o estado anterior e so executa acoes de saida
quando ha transicao real.

---

## N14 - Estado NORMAL

Nivel dentro da faixa esperada.

Acoes:
- LED verde ON; LEDs amarelo e vermelho OFF; rele OFF.
- `ThingSpeakClient::send(dist, NORMAL)` a cada 15s (rate limit interno).
- `BlynkClient::updateNivel(dist)` e `updateEstado(NORMAL)`.
- Sem alerta Telegram (exceto na entrada do estado apos retorno de ATENCAO).

---

## N15 - Estado ATENCAO

Nivel ultrapassou T_WARN. Requer monitoramento reforcado.

Acoes na entrada do estado:
- LED amarelo ON; LEDs verde e vermelho OFF; rele OFF.
- Calcula taxa via janela deslizante.
- Envia alerta Telegram de entrada (ignora cooldown).
- `BlynkClient::updateEstado("ATENCAO")` com notificacao push.
- `ThingSpeakClient::send(dist, 1)` imediato.
- Zera `estabilizacaoReportada` e `nivelBaixandoReportado`.

Acoes continuadas em ATENCAO:
- `BlynkClient` atualiza V0/V2/V3/V4/V5 a cada leitura valida.
- `ThingSpeakClient::send` a cada 15s (rate limit).
- Verifica estabilizacao: se `verificarEstabilizacao(taxa)` e `!estabilizacaoReportada`
  → envia mensagem de estabilizacao e seta `estabilizacaoReportada = true`.
- Verifica mudanca de sinal da taxa: se taxa ficou negativa e `!nivelBaixandoReportado`
  → envia mensagem de nivel baixando e seta `nivelBaixandoReportado = true`.
- Cooldown `ALERT_CD`: envia atualizacao periodica com nivel e taxa atual.
- Se WiFi indisponivel: `alertQueue.push(ATENCAO, dist, millis())`.

Escalada para RISCO e imediata se `dist < T_CRIT` — ignora cooldown.

---

## N16 - Estado RISCO

Nivel ultrapassou T_CRIT. Situacao critica.

Acoes na entrada do estado:
- LED vermelho ON; LEDs verde e amarelo OFF.
- Rele ON — sirene ativa.
- Calcula taxa via janela deslizante.
- Envia alerta Telegram de entrada em RISCO imediatamente (override de cooldown).
- `BlynkClient::updateEstado("RISCO")` com notificacao push de alta prioridade.
- `ThingSpeakClient::send(dist, 2)` imediato.
- Zera `estabilizacaoReportada` e `nivelBaixandoReportado`.
- `lastAlert = millis()`.

Acoes continuadas em RISCO:
- `BlynkClient` atualiza V0/V2/V3/V4/V5 a cada leitura valida.
- `ThingSpeakClient::send` a cada 15s.
- Verifica estabilizacao: se `verificarEstabilizacao(taxa)` e `!estabilizacaoReportada`
  → envia mensagem de estabilizacao em zona critica e seta `estabilizacaoReportada = true`.
- Verifica mudanca de sinal: se taxa negativa e `!nivelBaixandoReportado`
  → envia mensagem de nivel baixando e seta `nivelBaixandoReportado = true`.
- Cooldown expirado com taxa positiva → envia mensagem de risco crescente com nivel e taxa.
- Cooldown expirado com taxa negativa ou zero → envia atualizacao com nivel e taxa.
- Se WiFi indisponivel: fila + sirene e LED funcionam normalmente.

Sirene so desliga quando histerese satisfeita: `dist > T_CRIT + HYST`.
Mensagens Telegram de retorno sao disparadas na transicao de saida, nao aqui.

---

## N17 - Verificacao de condicao de saida

Avaliado ao final de cada iteracao do `loop()`. A logica depende do modo de operacao:

**Caminho B (operacao normal — `boiaOkFlg=true`, `sensorOkFlg=true`):**
- Saida quando: boia inativa E (`sensorOkFlg=false` OU `sm.getState()==NORMAL`).
- Ou seja: boia desativou e sensor confirma nivel normal (ou sensor nao e confiavel).

**Caminho C (boia suspeita — `boiaOkFlg=false`):**
- Boia e ignorada. Saida comandada exclusivamente pelo sensor retornando a NORMAL.
- `sm.getState() == NORMAL` → encerra monitoramento.
- Enquanto isso, o loop detecta reativacoes da boia e informa que ela continua
  ignorada (nao muda o comportamento).

**Caminho D (sensor suspeito — `sensorOkFlg=false`, `boiaOkFlg=true`):**
- Saida quando: boia inativa (sem exigir estado NORMAL do sensor).

Ao detectar saida, chama `encerrarMonitoramento(lastDist)`:
- Envia mensagem Telegram contextualizada (normal, boia suspeita ou sensor suspeito).
- Atualiza Blynk com STANDBY e ThingSpeak com NORMAL.
- `SleepManager::enterDeepSleep(sleepIntervalSec)` — nunca retorna.

---

## N18 - Encerrar monitoramento

Executado por `encerrarMonitoramento()`. Acao unica antes do deep sleep:

1. Seleciona mensagem Telegram conforme contexto:
   - `!sensorOkFlg && lastDist < 0`: encerrou sem confirmacao de nivel.
   - Demais casos: `"Monitoramento encerrado — nivel normalizado (Xcm)."`.
2. `blynk.updateAll(STANDBY, ...)` e `thingspeak.send(lastDist, NORMAL)`.
3. `SleepManager::enterDeepSleep(sleepIntervalSec)`:
   - Apaga todos os LEDs.
   - Configura `ext0` (GPIO_BOIA, nivel LOW) + timer (`sleepIntervalSec` segundos).
   - Chama `esp_deep_sleep_start()` — nunca retorna.
