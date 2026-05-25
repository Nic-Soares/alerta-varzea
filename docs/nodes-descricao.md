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
2. `digitalRead(GPIO_BOIA)` — verifica se o GPIO responde.
3. Dispara pulso de teste no JSN-SR04T e captura a distancia medida.
4. `WiFi.status()` — tenta reconexao se desconectado (nao critico; sistema opera
   em modo local se WiFi indisponivel).

**Logica de cruzamento boia x ultrassonico:**

Apos obter a distancia, o health check cruza o valor com o estado da boia:

```cpp
float dist = Sensors::medirDistancia();
bool boiaAtiva = (digitalRead(GPIO_BOIA) == LOW);

if (dist < T_WARN && !boiaAtiva) {
    // Agua subiu mas boia nao acionou — falha tecnica da boia
    // Vai para N08 com mensagem de falha de sensor
    return HEALTH_BOIA_FALHA;
}
if (dist < T_WARN && boiaAtiva) {
    // Boia ativa mas IRQ nao foi detectado — possivel miss de interrupcao
    // Inicia monitoramento como se fosse wake por IRQ
    return HEALTH_MONITORAR;
}
// dist > T_WARN — nivel normal, voltar ao deep sleep
return HEALTH_OK;
```

Resultado `HEALTH_BOIA_FALHA` ou falha de hardware leva para N08.
Resultado `HEALTH_MONITORAR` leva para N09 (inicia monitoramento completo).
Resultado `HEALTH_OK` retorna para N03 (deep sleep).

---

## N08 - Falha de sistema

Estado de alerta de infraestrutura, distinto dos estados de nivel de agua. Indica que
algo no proprio sistema nao esta funcionando. Cobre tres casos:

**Falha de hardware geral** (WDT, GPIO nao responde, etc.):
- LED azul pisca rapidamente (100ms on/off).
- Log Serial com descricao da falha.
- Se WiFi disponivel: alerta Telegram generico de falha de sistema.

**Falha tecnica da boia** (health check detecta dist < T_WARN mas boia inativa):
- Agua subiu o suficiente para cruzar T_WARN mas a boia nao acionou o IRQ —
  boia presa, desconectada ou com defeito mecanico/eletrico.
- LED azul pisca rapidamente.
- Log Serial: `"FALHA BOIA: dist=%dcm, boia inativa"`.
- Alerta Telegram: `"⚠️ AVISO TECNICO: Nivel em %dcm mas sensor boia nao acionou. Verificar boia."`.
- Importante: o nivel pode ser critico — a mensagem deixa claro que ha risco real
  mesmo sendo uma falha de sensor.

**Falha tecnica do sensor ultrassonico** (boia ativa mas sensor retorna leituras invalidas):
- Boia acionou o IRQ — ha agua. Mas o JSN-SR04T nao consegue medir a distancia
  de forma confiavel apos `SENSOR_FALHA_MAX` ciclos consecutivos invalidos.
- Os alertas fisicos permanecem **totalmente ativos**: LED amarelo ON (boia garante
  que ha agua), sirene se ja estava ativa.
- LED azul pisca rapidamente em adicao ao LED de estado — indica problema tecnico.
- Log Serial: `"FALHA SENSOR: %d leituras invalidas consecutivas, boia ativa"`.
- Alerta Telegram: `"⚠️ AVISO TECNICO: Sensor ultrass. sem leitura valida. Boia ativa — ha agua. Verificar sensor."`.
- Sistema NAO entra em deep sleep enquanto boia estiver ativa — continua tentando
  medir a cada ciclo. Se uma leitura valida retornar, zera o contador e retoma
  operacao normal.

Em todos os casos, se o problema for persistente e a boia desativar, retorna para N03.

---

## N09 - Verificacao WiFi com retry

Ponto de decisao apos wake por IRQ da boia. Tenta estabelecer conexao WiFi antes
de iniciar o monitoramento.

```cpp
WiFi.begin(ssid, pass);
int tentativas = 0;
while (WiFi.status() != WL_CONNECTED && tentativas < 3) {
    delay(5000);
    esp_task_wdt_reset();
    tentativas++;
    if (tentativas < 3) WiFi.reconnect();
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

## N17 - Verificacao de boia ativa

Ao final de cada ciclo de leitura, verifica `digitalRead(GPIO_BOIA) == LOW`:

- LOW (boia ativa): retorna para N12, novo ciclo de leitura.
- HIGH (agua baixou): apaga todos os LEDs de nivel, desliga sirene, envia mensagem
  Telegram "Monitoramento encerrado — nivel normalizado", atualiza Blynk com estado
  STANDBY, e chama `esp_deep_sleep_start()` via `SleepManager::enterDeepSleep()`.

A desativacao da boia nao aplica debounce separado. Um falso negativo momentaneo
apenas faz o sistema entrar em deep sleep e ser reativado pelo IRQ quase imediatamente,
o que na pratica e equivalente a permanecer ativo.
