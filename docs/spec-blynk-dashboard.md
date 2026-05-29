# Especificacao do painel Blynk — flood-monitor

**Status:** Referencia de implementacao
**Data:** 2025
**Framework:** Arduino (ESP32) — acesso via `HTTPClient.h`, sem biblioteca Blynk proprietaria

---

## Visao geral

O painel Blynk e o canal de monitoramento operacional em tempo real do sistema.
Permite ao operador visualizar o nivel atual, o estado do sistema e o status dos
sensores pelo app mobile durante um evento de alagamento.

A comunicacao e feita via **HTTP GET** para o endpoint Blynk HTTP API:

```
https://blynk.cloud/external/api/update?token={BLYNK_TOKEN}&{vPin}={valor}
```

O token e armazenado no NVS (chave `BLYNK_TOKEN`) e nunca hardcoded no codigo.

---

## Mapa de pinos virtuais

| Pino | Widget | Direcao | Dado | Unidade | Descricao |
|------|--------|---------|------|---------|-----------|
| V0 | Gauge — Nivel Atual | ESP32 → Blynk | Altura da agua | cm | Altura calculada a partir da leitura do sensor (ver calculo abaixo) |
| V2 | Gauge — Risco da Regiao | ESP32 → Blynk | Intensidade do risco | 0 / 50 / 100 | Reflete o estado atual da maquina de estados |
| V4 | Label — Direcionamento | ESP32 → Blynk | Texto descritivo | — | Taxa de variacao e projecao de tempo ate threshold |
| V7 | LED — BOIA | ESP32 → Blynk | Status tecnico da boia | 0 / 255 | 255 = boia OK (sem falha); 0 = falha tecnica detectada |
| V8 | LED — Sensor | ESP32 → Blynk | Status do ultrassonico | 0 / 255 | 255 = sensor OK; 0 = falha detectada |

---

## Descricao detalhada por widget

### V0 — Gauge: Nivel Atual

Exibe a altura da agua em centimetros.

O sensor ultrass^onico mede **distancia do topo ate a superficie da agua**.
Quanto menor a distancia lida, maior a altura da agua. A conversao e direta:

```
altura_cm = DIST_MAX - dist_cm
altura_cm = constrain(altura_cm, 0.0f, DIST_MAX)
```

`DIST_MAX` e a distancia medida com o recipiente vazio, armazenada no NVS
(chave `DIST_MAX`, default 25.0 cm). Deve ser calibrada fisicamente antes
do primeiro uso.

**Configuracao no app Blynk:**
- Tipo: Gauge
- Min: 0 / Max: `DIST_MAX` (ex: 25)
- Unidade: cm

---

### V2 — Gauge: Risco da Regiao

Reflete o estado atual da `StateMachine` como um valor numerico que aciona
o gradiente visual verde → amarelo → vermelho do widget:

| Estado | Valor enviado | Cor resultante |
|--------|:------------:|----------------|
| NORMAL | 0 | Verde |
| ATENCAO | 50 | Amarelo |
| RISCO | 100 | Vermelho |

**Configuracao no app Blynk:**
- Tipo: Gauge ou Level com gradiente de cor
- Min: 0 / Max: 100
- Gradiente: verde (0) → amarelo (50) → vermelho (100)

---

### V4 — Label: Direcionamento

Exibe texto descritivo sobre a dinamica do nivel: taxa de variacao em cm/min
e projecao de tempo ate o proximo threshold. Calculado a partir de uma janela
deslizante de 12 leituras consecutivas (intervalo de 500ms por leitura).

Exemplos de texto exibido:

```
"Subindo 2.3cm/min | Risco em 8min"
"Baixando 1.1cm/min"
"Estavel"
```

A taxa positiva indica nivel subindo (distancia diminuindo).
A projecao so e exibida quando a taxa e positiva e o threshold relevante
ainda nao foi atingido.

---

### V7 — LED: BOIA

Indica a saude tecnica do sensor boia — se uma falha foi detectada no circuito
ou comportamento da boia.

| Valor | Significado |
|:-----:|-------------|
| 255 | Boia OK — sem anomalia detectada |
| 0 | Falha tecnica — boia suspeita (Caminho C) |

A falha e declarada pelo health check quando o sensor ultrass^onico detecta
nivel acima de T_WARN mas a boia nao acionou o IRQ de wake (Caminho C do
`comportamento-operacional.md`). Reflete `boiaOkFlg` em `main.cpp`.

A boia ser tecnicamente OK nao significa que ha agua no momento — significa
que o sensor boia nao apresentou comportamento anomalo. O LED permanece 255
nos Caminhos A, B e D; vai para 0 apenas no Caminho C.

**Configuracao no app Blynk:** LED virtual, cor verde.

---

### V8 — LED: Sensor

Indica a saude do sensor ultrass^onico (JSN-SR04T / HC-SR04).

| Valor | Significado |
|:-----:|-------------|
| 255 | Sensor OK — leituras validas nas ultimas medicoes |
| 0 | Falha de sensor — leituras invalidas consecutivas >= SENSOR_FALHA_MAX |

O sensor e declarado em falha apos `SENSOR_FALHA_MAX` (padrao: 3) ciclos
consecutivos com leitura invalida (timeout ou leitura dentro do blind spot).
Cobre dois casos do `comportamento-operacional.md`:
- **Caminho D** (sensor nao corresponde na entrada): sistema opera em modo
  degradado com LED Amarelo fixo — escalada para RISCO impossibilitada.
- **N08c** (sensor falha durante monitoramento ativo): alertas fisicos
  permanecem no estado em que estavam (LED Amarelo se em ATENCAO, LED
  Vermelho + sirene se ja estava em RISCO).

**Configuracao no app Blynk:** LED virtual, cor verde.

---

## Frequencia de atualizacao

Os cinco pinos sao divididos em dois grupos com politicas distintas de envio.
Essa separacao e obrigatoria para respeitar o limite de **2.000 eventos/dia**
do plano gratuito Blynk.

### Grupo "dados" — V0 e V4

Valores que mudam continuamente durante o monitoramento. A frequencia de envio
escala com a urgencia do estado atual — quanto mais critico, mais atualizado
o gauge precisa estar no app.

**Politica: send-on-change com heartbeat adaptativo por estado**

```
envia se:
  |altura_atual - altura_ultimo_envio| >= DELTA_CM   (mudanca relevante)
  OU
  millis() - lastBlynkDataMs >= INTERVALO_MS          (heartbeat maximo)
```

Os parametros variam conforme o estado da `StateMachine`:

| Estado | Heartbeat | Delta minimo | Justificativa |
|--------|:---------:|:------------:|---------------|
| NORMAL | 60s | 1.0 cm | Nivel estavel, atualizacao informativa |
| ATENCAO | 30s | 0.5 cm | Situacao ativa, gauge deve refletir tendencia |
| RISCO | 20s | 0.3 cm | Situacao critica, maxima fidelidade do gauge |

- **Excecao:** enviados imediatamente em toda transicao de estado
  (`handleTransicao()`), independente de intervalo ou delta.
- Implementado em `BlynkClient::updateData(dist_cm, taxa, projecaoMin)`.
- `main.cpp` passa o estado atual para a logica de gate via `sm.getState()`.

### Grupo "status" — V2, V7, V8

Valores que mudam apenas em eventos pontuais (transicao de estado, falha de sensor,
mudanca de saude da boia).

- **Politica:** event-driven — enviado apenas quando o valor difere do ultimo
  enviado. O `BlynkClient` guarda internamente `_lastState`, `_lastBoiaOk`,
  `_lastSensorOk` e compara antes de disparar a requisicao.
- **Sem timer** — nao ha gate de tempo para este grupo.
- Implementado em `BlynkClient::updateStatus(state, boiaOk, sensorOk)`.

### Orcamento de eventos por evento de alagamento

Estimativa pessimista (so heartbeat, sem delta filter reduzindo envios):

| Fase | Duracao | Heartbeat | Envios V0+V4 |
|------|:-------:|:---------:|:------------:|
| NORMAL | 1h | 60s | 120 |
| ATENCAO | 3h | 30s | 720 |
| RISCO | 4h | 20s | 1.440 |
| V2+V7+V8 (on-change) | — | — | ~30 |
| **Total pior caso (8h)** | | | **~2.310** |

Na pratica, o delta filter reduz os envios durante periodos estaveis em RISCO
(nivel estabilizado no pico). Estimativa real conservadora: **~1.600 eventos**
para o pior caso de 8h — dentro do limite de 2.000/dia.

### Chamadas em `main.cpp`

| Situacao | Funcao chamada |
|----------|---------------|
| Loop de monitoramento (gate 30s) | `updateData(dist, taxa, proj)` |
| Transicao de estado (`handleTransicao`) | `updateData(...)` + `updateStatus(...)` |
| Falha de sensor (N08c) | `updateStatus(state, boiaOk, false)` |
| Falha de boia (N08a) | `updateStatus(ATENCAO, false, sensorOk)` |
| Caminho D periodico | `updateData(0, 0, 0)` + `updateStatus(ATENCAO, true, false)` |
| Health check (N07) | `updateData(dist, 0, 0)` + `updateStatus(state, boiaOk, sensorOk)` |
| Encerramento (`encerrarMonitoramento`) | `updateStatus(STANDBY, boiaOk, sensorOk)` |

---

## Interface `BlynkClient`

```cpp
class BlynkClient {
public:
    void configure(const char* token);
    bool hasCredentials() const;

    // Grupo dados: V0 + V4 — chamado periodicamente (gate 30s) e em transicoes
    bool updateData(float dist_cm, float taxa, float projecaoMin);

    // Grupo status: V2 + V7 + V8 — event-driven, so envia se valor mudou
    bool updateStatus(SystemState state, bool boiaOk, bool sensorOk);

private:
    char        _token[64]      = "";
    SystemState _lastState      = STANDBY;
    bool        _lastBoiaOk     = true;
    bool        _lastSensorOk   = true;
    bool        _statusSynced   = false;  // falso ate o primeiro envio

    static String direcionamentoText(float taxa, float projecaoMin);
    static int    stateCode(SystemState s);
};
```

`updateStatus` compara os parametros com `_lastState`, `_lastBoiaOk` e
`_lastSensorOk`. So realiza a requisicao HTTP se ao menos um valor diferir
(ou se `_statusSynced == false`, forcando sincronizacao no primeiro envio).

> **Atencao:** o parametro `boiaOk` em `updateStatus` deve ser `boiaOkFlg`
> (flag de saude tecnica), **nao** `Sensors::boiaAtiva()` (estado fisico).
> V7 e um indicador tecnico — reflete se a boia apresentou anomalia, nao se
> ha agua no momento.

---

## Calculo da altura da agua (V0)

O sensor mede **distancia do topo ate a superficie da agua**. A altura da agua
e o complemento dessa distancia em relacao ao recipiente vazio:

```cpp
float altura_cm = cfg.distMax - dist_cm;
altura_cm = constrain(altura_cm, 0.0f, cfg.distMax);
```

`DIST_MAX` deve ser gravado no NVS durante a calibracao inicial, medindo a
distancia que o sensor reporta com o recipiente vazio.

> **Nova chave NVS necessaria:** `DIST_MAX` (`distMax`, float, default 25.0 cm).
> Adicionar em `PersistedConfig` e em `loadConfig()`.

---

## Formato do texto de direcionamento (V4)

```
taxa > 0  e projecao > 0:   "Subindo 2.3cm/min | Risco em 8min"
taxa > 0  e projecao <= 0:  "Subindo 2.3cm/min"
taxa < 0:                   "Baixando 1.1cm/min"
|taxa| < TAXA_ESTAVEL:      "Estavel"
```

A projecao so e incluida quando `taxa > 0` e o threshold relevante ainda nao
foi atingido (`projecaoMin > 0`).

---

## Notas de implementacao

- Toda comunicacao usa `HTTPClient.h` com HTTPS. Nao usar a biblioteca Blynk
  proprietaria para evitar conflitos de dependencias no PlatformIO.
- `updateData` e `updateStatus` verificam `WiFi.status() == WL_CONNECTED`
  internamente — nao bloqueia o `loop()` se WiFi estiver indisponivel.
- O `BLYNK_TOKEN` nunca deve aparecer em logs Serial em producao.
- Os thresholds T_WARN e T_CRIT sao somente leitura pelo painel — qualquer
  alteracao deve ser feita via sketch de setup gravando no NVS.
- `lastBlynkDataMs` e `lastBlynkDistSent` em `main.cpp` controlam o gate do
  grupo dados. O intervalo e o delta sao selecionados em funcao de `sm.getState()`
  a cada ciclo — NORMAL=60s/1.0cm, ATENCAO=30s/0.5cm, RISCO=20s/0.3cm.
