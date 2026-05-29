# Descrição detalhada dos nós do diagrama operacional

**Framework:** Arduino via PlatformIO
**Alertas:** Telegram Bot API (`@AlertaAlagamentoBot`)
**IDs:** N01 a N18

---

## N01 - Início

Ponto de entrada do firmware. Ocorre em dois casos: primeiro boot após gravação do
firmware, ou qualquer reboot subsequente (queda de energia, WDT timeout, fim do ciclo
de deep sleep). No Arduino com ESP32, o ESP-IDF executa inicializações internas antes
de chamar `setup()`. Não há persistência de variáveis em RAM entre reboots — toda
informação que precisa sobreviver é lida das `Preferences` (NVS).

---

## N02 - Inicialização

Executado na função `setup()`. Sequência:

1. `pinMode(GPIO_LED_AML, OUTPUT)` + `digitalWrite(GPIO_LED_AML, LOW)` — GPIO 5 (LED
   amarelo) configurado antes de qualquer outra operação para evitar nível flutuante.
2. `Serial.begin(115200)` — canal de diagnóstico.
3. `Actuators::init()` e `Sensors::init()` — configura todos os GPIOs de atuadores e
   sensores, garante estado inicial (todos LEDs LOW, TRIG LOW).
4. `loadConfig()` — abre namespace NVS `flood-cfg`, verifica `schema` (v15). Se a
   versão for diferente, regrava todos os defaults (incluindo credenciais hardcoded em
   `Config.h` e o novo `BOIA_MAX`). Carrega todos os campos de `PersistedConfig` do NVS.
5. Incrementa `bootCount` e persiste via `saveCounters()`.
6. `telegram.configure()`, `blynk.configure()`, `thingspeak.configure()` — inicializa
   clientes de conectividade com credenciais carregadas do NVS.
7. `esp_task_wdt_add(NULL)` — registra a task corrente no WDT.
8. `attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE)` — ISR
   marcada `IRAM_ATTR`; apenas seta `boiaFlag=true` e registra `boiaTick=millis()`.
9. Self-test visual apenas em power-on (`WAKEUP_UNDEFINED`): pisca VRD, VRM, AZL
   em sequência (150ms cada). GPIO 5 (LED amarelo) excluído — strapping pin.

---

## N04 - Wake por IRQ da boia

O ESP32 acorda do deep sleep porque o pino GPIO_BOIA foi para nível LOW, indicando
que a boia foi levantada pela água. O wake é detectado via `esp_sleep_get_wakeup_cause()`
que retorna `ESP_SLEEP_WAKEUP_EXT0`.

A ISR `onBoiaISR` é declarada com `IRAM_ATTR`:

```cpp
void IRAM_ATTR onBoiaISR() {
    boiaTick = millis();
    boiaFlag = true;
}
```

O health check (N07) não é executado nesse caminho — o sistema vai direto para N06.

---

## N05 - Wake por timer periódico

O ESP32 acorda porque o timer configurado via `esp_sleep_enable_timer_wakeup` expirou.
O intervalo é `HC_INTERVAL` segundos (padrão 60s, configurável via `Preferences`).

Esse wake não indica evento físico. Seu único propósito é executar o health check (N07)
para verificar se o sistema continua operacional.

---

## N06 - Debounce / Confirmar boia

Filtro por software para eliminar falsas leituras da boia:

```cpp
static bool confirmarBoiaAtiva() {
    delay(cfg.debounceMs);
    esp_task_wdt_reset();
    return Sensors::boiaAtiva();  // digitalRead(GPIO_BOIA) == LOW
}
```

Aguarda `DEBOUNCE_MS` (padrão 200ms) e lê o estado atual do pino. Se ainda LOW, boia
confirmada — segue para N09/monitoramento. Se voltou para HIGH, trata como ruído e
entra em deep sleep com `sleepIntervalSec` (30s).

---

## N07 - Health Check

Wake por timer — executado em `handleTimerWake()`. Sequência:

1. Incrementa `healthCount` e persiste no NVS.
2. `connectWifi()` (bloqueante, 3 tentativas × 5s) + drena `AlertQueue` se conectou.
3. `HealthCheck::run(cfg, dist)` — mede distância filtrada e lê estado da boia.

Lógica em `HealthCheck::run()`:

```cpp
if (distOut < 0.0f)         return HEALTH_SENSOR_FALHA;  // sem leitura válida
if (dist < T_WARN && !boia) return HEALTH_BOIA_FALHA;    // sensor em alerta, boia inativa
if (dist < T_WARN &&  boia) return HEALTH_MONITORAR;     // boia ativa, IRQ foi perdido
return HEALTH_OK;
```

| Resultado | Ação em `handleTimerWake()` |
|-----------|----------------------------|
| `HEALTH_OK` | LED verde + LED azul breve; atualiza Blynk/ThingSpeak; entra em deep sleep |
| `HEALTH_SENSOR_FALHA` | Alerta Telegram; 3 piscadas longas no LED azul; entra em deep sleep |
| `HEALTH_BOIA_FALHA` | Seta `boiaOkFlg=false`; alerta Telegram; atualiza Blynk; **inicia monitoramento** |
| `HEALTH_MONITORAR` | Boia estava ativa — confirma via N06; inicia monitoramento |

---

## N08a — Health: Falha de Boia

Detectado em `handleTimerWake()` quando `HealthCheck::run()` retorna `HEALTH_BOIA_FALHA`
(`dist < T_WARN`, boia inativa no timer wake). A água subiu acima de T_WARN mas a boia
não acionou o IRQ — boia presa, desconectada ou com defeito.

Ações:
- Seta `boiaOkFlg = false`.
- Alerta Telegram: `"⚠️ AVISO TÉCNICO: Nível em Xcm mas sensor boia não acionou."`
- Atualiza Blynk e ThingSpeak.
- Inicia monitoramento com sensor como árbitro (Caminho C).

---

## N08b — Health: Falha de Sensor

Detectado em `handleTimerWake()` quando `HealthCheck::run()` retorna `HEALTH_SENSOR_FALHA`.

Ações:
- Alerta Telegram de falha técnica do sensor.
- Atualiza Blynk com estado STANDBY.
- 3 piscadas longas no LED azul.
- Entra em deep sleep (`hcIntervalSec`).

---

## N08c — Loop: Falha de Sensor

Detectado em `monitoringCycle()` quando `Sensors::getFalhasConsecutivas() >= sensorFalhaMax`
(padrão 3 ciclos inválidos consecutivos com boia ativa).

**Ciclos inválidos (`dist < 0`):**
- Seta `sensorOkFlg = false` (apenas na transição OK → FALHA).
- Alerta Telegram: sensor sem leitura válida, boia confirma água.
- Alertas físicos permanecem ativos.
- LED azul muda para "3 piscadas rápidas".

**Boia ativa mas `dist >= T_WARN` (Caminho D):**
- Detectado apenas no estado STANDBY, após `sensorFalhaMax` ciclos consecutivos.
- Indica sensor suspeito: reporta zona normal mas boia está ativa.
- Seta `sensorOkFlg = false`, ativa LED amarelo, alerta Telegram.
- StateMachine não avança enquanto sensor for suspeito.

---

## N08d — Loop: Falha de Boia (transição B→C)

Detectado em `loop()` durante monitoramento ativo (Caminho B) quando:
- Boia desativa (`!Sensors::boiaAtiva()`)
- Sensor ainda indica zona de perigo clara: `RISCO` OU (`ATENCAO` com `dist < T_WARN - HYST`)
- Condição mantida por `boiaFalhaMax` ciclos consecutivos (padrão 6, ~30s)

Ações:
- Seta `boiaOkFlg = false`.
- Alerta Telegram: `"⚠️ AVISO TÉCNICO: Nível em Xcm mas sensor boia não acionou."`
- Atualiza Blynk com `boiaOk=false`.
- Sistema continua em monitoramento — migra para comportamento do Caminho C.
- A partir deste ponto, boia é ignorada para transições de estado.

**Zona de transição (não dispara N08d):** Se boia desativa com `dist >= T_WARN - HYST`,
é tratado como recessão natural — a StateMachine usa isso como confirmação dual para
transição ATENÇÃO → NORMAL (ver ADR-003).

---

## N09 - Verificação WiFi

Tenta conexão WiFi via `connectWifi()`:
- 3 tentativas × 5s = 15s máximos.
- Se conectar, drena `AlertQueue` antes de iniciar monitoramento.
- Se não conectar, segue em modo local (LEDs e sirene funcionam normalmente).

Reconexão não-bloqueante durante monitoramento: `tryReconnectWifi()` a cada iteração
do `loop()`, com gate de 30s entre tentativas e timeout de 10s.

---

## N10 - Entrada no monitoramento

Executado uma única vez em `iniciarMonitoramento()`:

- `sm.configure(tWarn, tCrit, hyst)` — configura thresholds da StateMachine.
- `Actuators::setEstado(ATENCAO)` — LED amarelo imediatamente.
- Inicializa/reseta todos os contadores: `lastAlertMs`, `lastCycleMs`, `normalConsec`,
  `caminhoD_cnt`, `boiaFalhaCnt`, `lastValidDist`, `rtcLastAltura`.
- **Não envia mensagem Telegram** de "monitoramento iniciado" — a primeira transição
  de estado já notifica com o nível real.

---

## N11 - Modo local

Monitoramento ativo sem WiFi. Mesmo fluxo que N10 com `wifiOk=false`.

Alertas enfileirados em `AlertQueue` (fila circular em RAM, max 20 entradas).
Ao reconectar, `drainQueue()` envia os alertas pendentes com prefixo `[T+Xs]`.

---

## N12 - Leitura do sensor ultrassônico

Ciclo de `LEITURAS_CICLO` (padrão 5) medições, retorna a mediana das válidas.
Executado a cada `CYCLE_INTERVAL_MS` (padrão 5000ms = 5s).

Filtragem de ruído: mínimo `LEITURAS_MIN` válidas para aceitar o ciclo; caso contrário
retorna `-1.0f`. Leituras abaixo do blind spot (2cm) são descartadas.

Janela deslizante de taxa: 12 entradas × 5s = 60s de histórico.

---

## N13 - Comparação com thresholds (StateMachine)

Implementado em `StateMachine::update(float dist_cm, bool boiaAtiva)`.

```
dist < T_CRIT                              →  RISCO
dist < T_WARN                              →  ATENÇÃO (de STANDBY/NORMAL)

ATENÇÃO → NORMAL (sensor sozinho):         dist >= T_WARN + HYST  (≥17.5cm)
ATENÇÃO → NORMAL (boia+sensor):            !boiaAtiva && dist >= T_WARN - HYST  (≥16.5cm)
RISCO → ATENÇÃO:                           dist > T_CRIT + HYST  (>11.5cm)
```

Quando `boiaOkFlg = false` (Caminho C), `boiaAtiva = true` é passado, neutralizando
o critério boia+sensor. Sensor opera como árbitro exclusivo.

A última leitura válida é salva em `lastValidDist` para uso na detecção N08d.

---

## N14 - Estado NORMAL

- LED verde ON; demais LEDs de estado OFF; relé OFF.
- Blynk e ThingSpeak atualizados.

---

## N15 - Estado ATENÇÃO

Entrada:
- LED amarelo ON.
- Alerta Telegram com nível e taxa (ignora cooldown).
- Blynk e ThingSpeak atualizados.

Continuação:
- Atualização periódica adaptativa: 30s/1.5cm delta.
- Detecta estabilização (5 ciclos estáveis) e mudança de sinal da taxa.
- Cooldown periódico de status se estabilização não reportada.

---

## N16 - Estado RISCO

Entrada:
- LED vermelho ON; relé ON (sirene).
- Alerta Telegram imediato (override de cooldown).
- Blynk e ThingSpeak atualizados.

Continuação:
- Atualização periódica adaptativa: 20s/1.0cm delta.
- Alertas periódicos a cada `alertCdSec` (crescente ou estabilizado, por taxa).
- Sirene só desliga na transição RISCO → ATENÇÃO.

---

## N17 - Verificação de condição de saída

Avaliado ao final de cada iteração do `loop()`.

**Detecção B→C (antes da avaliação de saída):**
Se `boiaOkFlg=true` e boia desativa com sensor em zona de perigo: incrementa
`boiaFalhaCnt`. Ao atingir `boiaFalhaMax` ciclos, declara N08d e seta `boiaOkFlg=false`.
Se boia está ativa ou sensor na zona de transição: reseta `boiaFalhaCnt`.

**Caminho B (`boiaOkFlg=true`):**
- `normalEstavel = (!sensorOkFlg || sm.getState() == NORMAL)`
- Incrementa `normalConsec` quando `!boiaAtiva && normalEstavel`
- Sai quando `normalConsec >= 3`

**Caminho C (`boiaOkFlg=false`):**
- Boia ignorada. Sai quando `sm.getState() == NORMAL`.

**Caminho D (`sensorOkFlg=false`, `boiaOkFlg=true`):**
- `!sensorOkFlg` faz `normalEstavel=true` — sai quando boia desativa por 3 ciclos.

---

## N18 - Encerrar monitoramento

Executado por `encerrarMonitoramento()`:

1. Seleciona mensagem Telegram conforme contexto (sensor suspeito, boia suspeita, normal).
2. `blynk.updateData(...)` + `blynk.updateStatus(STANDBY, ...)` + `thingspeak.send(...)`.
3. `SleepManager::enterDeepSleep(sleepIntervalSec)` — nunca retorna.
   - Configura `ext0` (GPIO_BOIA, nível LOW) + timer (`sleepIntervalSec` segundos).
   - Todas as variáveis RAM (incluindo `boiaOkFlg`, `sensorOkFlg`, flags) são resetadas
     no próximo boot — cada sessão começa limpa.
