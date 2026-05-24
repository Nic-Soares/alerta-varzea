# Especificacao dos canais de comunicacao

**Canais:** Telegram, Blynk, ThingSpeak
**Framework:** Arduino via PlatformIO
**Bot:** `@AlertaAlagamentoBot`

---

## ThingSpeak — historico de serie temporal

Envia a cada 15s (rate limit do plano gratuito).

| Field | Dado | Tipo | Descricao |
|-------|------|------|-----------|
| `field1` | `dist_cm` | float | Distancia medida em cm |
| `field2` | `estado` | int | 0=NORMAL, 1=ATENCAO, 2=RISCO |

O grafico de `field1` ao longo do tempo mostra a curva do nivel subindo e baixando.
O `field2` permite filtrar e colorir eventos no dashboard do ThingSpeak.

---

## Blynk — painel operacional do morador

O morador abre o app para ver o estado atual enquanto esta longe da regiao.
O painel cobre duas areas: **nivel da agua** e **saude do sistema**.

### Pinos virtuais

| Virtual Pin | Widget | Dado | Descricao |
|-------------|--------|------|-----------|
| `V0` | Gauge | `dist_cm` (float) | Nivel atual em cm — escala 0 a altura maxima |
| `V1` | LED colorido | estado (0/1/2) | Verde=NORMAL, Amarelo=ATENCAO, Vermelho=RISCO |
| `V2` | Label | texto do estado | "NORMAL" / "WARNING" / "CRITICAL" |
| `V3` | Label | taxa cm/min | "Rate: +2.3 cm/min" ou "Rate: -1.1 cm/min" |
| `V4` | Label | projecao | "Risk in ~8 min" ou "Stable" ou "Receding" |
| `V5` | Label | timestamp | "Last reading: 14:32:07" |
| `V6` | LED | WiFi OK | Verde=conectado, Vermelho=offline |
| `V7` | LED | boia OK | Verde=OK, Vermelho=falha detectada |
| `V8` | LED | sensor OK | Verde=OK, Vermelho=falha detectada |

### Atualizacao dos pinos

- `V0`, `V2`, `V3`, `V4`, `V5`: a cada ciclo de leitura valida (~500ms)
- `V1`: apenas em mudanca de estado
- `V6`, `V7`, `V8`: apenas quando o status mudar (evitar eventos desnecessarios)

---

## Telegram — alertas e projecoes inteligentes

### Janela deslizante para calculo de taxa

```cpp
#define JANELA_LEITURAS     12    // 12 x 500ms = 6s de historico
#define TAXA_ESTAVEL_CM_MIN 0.5f  // abaixo disso = estabilizado
#define LEITURAS_ESTAVEL    5     // ciclos consecutivos estaveis

struct Leitura {
    float dist_cm;
    unsigned long ts_ms;
};

Leitura janela[JANELA_LEITURAS];
int jIdx   = 0;
int jCount = 0;

float calcularTaxa() {
    if (jCount < 2) return 0.0f;
    int mais_antiga = (jIdx - jCount + JANELA_LEITURAS) % JANELA_LEITURAS;
    int mais_recente = (jIdx - 1 + JANELA_LEITURAS) % JANELA_LEITURAS;
    float deltaDist = janela[mais_antiga].dist_cm - janela[mais_recente].dist_cm;
    float deltaMin  = (janela[mais_recente].ts_ms - janela[mais_antiga].ts_ms) / 60000.0f;
    if (deltaMin < 0.001f) return 0.0f;
    return deltaDist / deltaMin; // positivo = subindo, negativo = baixando
}

float projetarMinutos(float distAtual, float threshold, float taxa) {
    if (taxa <= 0) return -1.0f; // nao esta subindo
    return (distAtual - threshold) / taxa;
}
```

### Criterio de estabilizacao

```cpp
static int ciclosEstaveis = 0;

bool verificarEstabilizacao(float taxa) {
    if (fabsf(taxa) < TAXA_ESTAVEL_CM_MIN) {
        ciclosEstaveis++;
    } else {
        ciclosEstaveis = 0;
    }
    return ciclosEstaveis >= LEITURAS_ESTAVEL;
}
```

---

### Mensagens por situacao

Todas as mensagens incluem nivel atual, taxa e projecao quando disponivel.

#### Entrada em WARNING (ATENCAO)

```
⚠️ WARNING: Water level at {dist}cm and rising ({taxa:.1f} cm/min).
Risk threshold in ~{min} min if rate holds.
```

Se taxa nao disponivel ainda (janela incompleta):
```
⚠️ WARNING: Water level at {dist}cm. Calculating rate...
```

#### Estabilizacao em WARNING

```
📊 Level stabilized at {dist}cm in warning zone.
Current rate: {taxa:.1f} cm/min. Monitoring.
```

#### Entrada em CRITICAL (RISCO)

```
🚨 CRITICAL: Water level reached {dist}cm ({taxa:.1f} cm/min).
Danger zone active. Siren on. Consider evacuation.
```

#### Nivel subindo em CRITICAL

Repetido a cada cooldown expirado enquanto taxa positiva:
```
🚨 CRITICAL RISING: Level at {dist}cm, still rising ({taxa:.1f} cm/min).
Evacuate the area immediately.
```

#### Estabilizacao em CRITICAL

```
⚠️ Level stabilized in critical zone at {dist}cm.
Rate: {taxa:.1f} cm/min. Stay alert — siren remains active.
```

#### Nivel comecando a baixar (em qualquer estado elevado)

Disparado quando taxa muda de positiva para negativa apos janela estavel:
```
📉 Level receding. Current: {dist}cm. Rate: {taxa:.1f} cm/min.
Monitoring stabilization.
```

#### Retorno de CRITICAL para WARNING

```
✅ Level back to warning zone ({dist}cm). Siren off.
Still above normal — monitoring continues.
```

#### Retorno para NORMAL

```
✅ ALL CLEAR: Level back to normal ({dist}cm).
System returning to standby. Stay safe.
```

---

### Logica de disparo das mensagens

```
Transicao de estado         → mensagem de entrada (ignora cooldown)
Estabilizacao detectada     → mensagem de estabilizacao (uma vez por estabilizacao)
Taxa muda de sinal          → mensagem de receding (uma vez por mudanca)
Cooldown expirado em RISCO  → mensagem repetida (RISING ou STABILIZED conforme taxa)
Retorno entre estados       → mensagem de retorno (ignora cooldown)
```

A estabilizacao e a mudanca de taxa sao eventos unicos — nao repetem ate que o
estado mude e a condicao ocorra novamente.

---

### Variaveis de estado para controle das mensagens

```cpp
bool estabilizacaoReportada  = false; // zerada em toda transicao de estado
bool recedingReportado       = false; // zerado quando taxa volta a positiva
float taxaAnterior           = 0.0f;  // detectar mudanca de sinal
```
