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

1. `Serial.begin(115200)` — canal de diagnostico durante desenvolvimento.
2. `Preferences.begin("flood-cfg", true)` — abre namespace NVS em modo leitura
   e carrega todos os thresholds e credenciais. Se uma chave nao existir, o firmware
   usa o valor `#define DEFAULT_*` definido em `Config.h`.
3. `esp_task_wdt_add(NULL)` — registra a `loopTask` no WDT ja inicializado pelo
   framework Arduino. Nao chamar `esp_task_wdt_init()` novamente — ja foi feito
   internamente.
4. `pinMode` para todos os GPIOs de sensores e atuadores.
5. `digitalWrite(GPIO_TRIG, LOW)` — garante estado inicial do sensor.
6. `attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE)` — registra
   a ISR da boia para detectar tanto ativacao quanto desativacao.
7. Instancia os objetos de conectividade (`TelegramClient`, `BlynkClient`,
   `ThingSpeakClient`, `WiFiManager`, `AlertQueue`).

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
O intervalo e `HC_INTERVAL` segundos (padrao 300s, configuravel via `Preferences`).

Esse wake nao indica evento fisico. Seu unico proposito e executar o health check (N07)
para verificar se o sistema continua operacional. Apos o health check com resultado OK,
o sistema retorna ao deep sleep sem iniciar monitoramento.

---

## N06 - Debounce

Filtro por software para eliminar falsas leituras causadas pela oscilacao mecanica da
boia na superficie da agua. A ISR apenas seta a flag e o timestamp; o debounce e
avaliado no `loop()`:

```cpp
if (boiaFlag && (millis() - boiaTick >= debounce_ms)) {
    boiaFlag = false;
    bool ativo = (digitalRead(GPIO_BOIA) == LOW);
    // processa mudanca de estado
}
```

Apos `DEBOUNCE_MS` (padrao 200ms), le o estado atual do pino. Se ainda LOW, ativacao
e valida. Se voltou para HIGH, trata como ruido e retorna ao sleep. Valor ajustavel
via `Preferences` sem reflash.

---

## N07 - Health Check

Rotina executada a cada wake por timer. Implementada em `HealthCheck::run()`:

1. `esp_task_wdt_reset()` — confirma que o firmware chegou ate aqui sem travar.
2. Dispara pulso de teste no JSN-SR04T e verifica se o eco retorna dentro do timeout.
3. `digitalRead(GPIO_BOIA)` — verifica se o GPIO responde.
4. `WiFi.status()` — tenta reconexao se desconectado (nao critico; sistema opera
   em modo local se WiFi indisponivel).

Falha em qualquer verificacao leva para N08. Resultado OK retorna para N03.

---

## N08 - Falha de sistema

Estado de alerta de infraestrutura, distinto dos estados de nivel de agua. Indica que
algo no proprio sistema nao esta funcionando.

Acoes:
- LED azul pisca rapidamente (100ms on/off) — diferente do standby (1s on/off)
  e do operacional normal (fixo).
- Log no Serial com descricao da falha.
- Se WiFi disponivel: envia alerta Telegram informando a falha detectada.
- Retorna para N03 (deep sleep) — o problema pode ser transiente.

---

## N09 - Verificacao WiFi com retry

Ponto de decisao apos wake por IRQ da boia. Tenta estabelecer conexao WiFi antes
de iniciar o monitoramento.

```cpp
WiFi.begin(ssid, pass);
int tentativas = 0;
while (WiFi.status() != WL_CONNECTED && tentativas < 3) {
    delay(5000);
    tentativas++;
}
bool wifiOK = (WiFi.status() == WL_CONNECTED);
```

Apos 3 falhas: `wifiOK = false`, segue para N11 (modo local). O `esp_task_wdt_reset()`
deve ser chamado durante os `delay(5000)` para evitar reboot do WDT.

---

## N10 - MONITORANDO com WiFi

Estado inicial de monitoramento com conectividade disponivel. Executado uma vez
ao entrar no estado:

- LED verde ON, LED azul fixo (ambos simultaneos).
- Envia mensagem Telegram: "Sistema de monitoramento ativo".
- Atualiza Blynk: LED virtual verde, campo de estado "NORMAL", gauge em zero.
- Inicializa estado da `StateMachine` como NORMAL.

Apos as acoes de entrada, o loop de leitura do ultrassonico (N12) comeca.

---

## N11 - Modo local

Monitoramento ativo sem WiFi. Alertas fisicos funcionam integralmente.

O que funciona: leitura do ultrassonico, todos os LEDs, sirene via rele, log Serial.
O que nao funciona: Telegram, Blynk, ThingSpeak.

Alertas que normalmente iriam ao Telegram sao enfileirados em `AlertQueue` (fila
circular em RAM, max 20 entradas via `ALERT_QUEUE_MAX_SIZE`). Quando WiFi reconectar
(verificado a cada `HC_INTERVAL` pelo health check em background), a fila e drenada
para o Telegram com intervalo de 1s entre mensagens.

LED azul pisca rapidamente para sinalizar modo local ao operador presencialmente.

---

## N12 - Leitura do sensor ultrassonico

Nucleo do loop de monitoramento. Executa a medicao via `pulseIn()`:

```cpp
digitalWrite(GPIO_TRIG, LOW);  delayMicroseconds(2);
digitalWrite(GPIO_TRIG, HIGH); delayMicroseconds(10);
digitalWrite(GPIO_TRIG, LOW);
long dur  = pulseIn(GPIO_ECHO, HIGH, 30000); // timeout 30ms
float dist = (dur * 0.0343f) / 2.0f;
```

Validacao: se `dist < BLIND_SPOT_CM` (20cm) ou `dur == 0` (timeout), leitura e
descartada e novo ciclo e aguardado. Os thresholds `T_WARN` e `T_CRIT` sao carregados
das `Preferences` na inicializacao e passados para a `StateMachine`.

---

## N13 - Comparacao com thresholds

Ponto de decisao implementado em `StateMachine::update(float dist_cm)`. Compara
a distancia medida com os thresholds e aplica histerese nas transicoes de retorno
(ver ADR-003). Retorna o novo estado. O `main.cpp` compara o retorno com o estado
anterior e so executa acoes de saida quando ha transicao real.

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

Acoes:
- LED amarelo ON; LEDs verde e vermelho OFF; rele OFF.
- `TelegramClient::sendAlert(ATENCAO, dist, millis())` com cooldown de `ALERT_CD`s
  entre mensagens. Cooldown e verificado via `millis()` — sem bloqueio do loop.
- `BlynkClient::updateEstado(ATENCAO)` e notificacao push.
- `ThingSpeakClient::send(dist, ATENCAO)` a cada 15s.
- Se WiFi indisponivel: `alertQueue.push(ATENCAO, dist, millis())`.

Escalada para RISCO e imediata se `dist < T_CRIT` no proximo ciclo — ignora cooldown.

---

## N16 - Estado RISCO

Nivel ultrapassou T_CRIT. Situacao critica.

Acoes:
- LED vermelho ON; LEDs verde e amarelo OFF.
- Rele ON — sirene ativa.
- `telegram.resetCooldown()` seguido de `sendAlert(RISCO, dist, millis())` imediato,
  independente do cooldown anterior (override de escalada — ver ADR-005).
- `BlynkClient::updateEstado(RISCO)` com notificacao push de alta prioridade.
- `ThingSpeakClient::send(dist, RISCO)` a cada 15s.
- Enquanto em RISCO, repete alerta Telegram a cada ciclo de cooldown expirado.
- Se WiFi indisponivel: fila + sirene e LED funcionam normalmente.

Sirene so desliga quando histerese de T_CRIT satisfeita: `dist > T_CRIT + HYST`.

---

## N17 - Verificacao de boia ativa

Ao final de cada ciclo de leitura, verifica `digitalRead(GPIO_BOIA) == LOW`:

- LOW (boia ativa): retorna para N12, novo ciclo de leitura.
- HIGH (agua baixou): apaga todos os LEDs de nivel, desliga sirene, envia mensagem
  Telegram "Monitoramento encerrado — nivel normalizado", atualiza Blynk com estado
  STANDBY, e chama `esp_deep_sleep_start()` via `SleepManager::enterDeepSleep()`.

A desativacao da boia nao aplica debounce separado. Um falso negativo momentaneo
apenas faz o sistema entrar em deep sleep e ser reativado pelo IRQ quase imediatamente,
o que na pratica e equivalente a permanecer ativo.
