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
| `V2` | Label | texto do estado | "NORMAL" / "ATENCAO" / "RISCO" |
| `V3` | Label | taxa cm/min | "Taxa: +2.3 cm/min" ou "Taxa: -1.1 cm/min" |
| `V4` | Label | projecao | "Risco em ~8 min" ou "Estavel" ou "Baixando" |
| `V5` | Label | uptime | "Xs" onde X = millis()/1000 desde o boot |
| `V6` | LED | WiFi OK | Verde=conectado, Vermelho=offline |
| `V7` | LED | boia OK | Verde=OK, Vermelho=falha detectada |
| `V8` | LED | sensor OK | Verde=OK, Vermelho=falha detectada |

### Atualizacao dos pinos

Todos os pinos V0-V8 sao atualizados juntos via `BlynkClient::updateAll()`:

- **Em transicao de estado** (`handleTransicao()`): imediatamente, sem gate de tempo.
- **Em monitoramento continuo** (`monitoringCycle()`): rate-limitado a 1 req/10s
  (`lastBlynkMs`). Plano gratuito Blynk suporta ~1 req/s; 10s e margem segura para
  multiplas atualizacoes por ciclo (sensor + status flags).
- **V6, V7, V8** (flags de saude): atualizados junto com os demais em cada chamada
  `updateAll()` — nao ha gate separado para mudancas de status.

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

#### Entrada em ATENCAO

```
⚠️ ATENCAO: Nivel em {dist}cm e subindo ({taxa:.1f} cm/min).
Risco em ~{min} min se a taxa se mantiver.
```

Se taxa nao disponivel ainda (janela incompleta):
```
⚠️ ATENCAO: Nivel em {dist}cm. Calculando taxa...
```

#### Estabilizacao em ATENCAO

```
📊 Nivel estabilizado em {dist}cm na zona de atencao.
Taxa atual: {taxa:.1f} cm/min. Monitorando.
```

#### Entrada em RISCO

```
🚨 RISCO: Nivel critico em {dist}cm ({taxa:.1f} cm/min).
Sirene ativada. Considere evacuar a area.
```

#### Nivel subindo em RISCO

Repetido a cada cooldown expirado enquanto taxa positiva:
```
🚨 RISCO CRESCENTE: Nivel em {dist}cm, ainda subindo ({taxa:.1f} cm/min).
Evacue a area imediatamente.
```

#### Estabilizacao em RISCO

```
⚠️ Nivel estabilizado na zona critica em {dist}cm.
Taxa: {taxa:.1f} cm/min. Sirene permanece ativa. Fique alerta.
```

#### Nivel comecando a baixar (em qualquer estado elevado)

Disparado quando taxa muda de positiva para negativa apos janela estavel:
```
📉 Nivel comecando a baixar. Atual: {dist}cm. Taxa: {taxa:.1f} cm/min.
Monitorando estabilizacao.
```

#### Retorno de RISCO para ATENCAO

```
✅ Nivel retornou a zona de atencao ({dist}cm). Sirene desligada.
Ainda acima do normal — monitoramento continua.
```

#### Retorno para NORMAL

```
✅ TUDO CERTO: Nivel voltou ao normal ({dist}cm).
Sistema retornando ao modo de espera. Fique seguro.
```

---

### Logica de disparo das mensagens

```
Transicao de estado         → mensagem de entrada (ignora cooldown)
Estabilizacao detectada     → mensagem de estabilizacao (uma vez por estabilizacao)
Taxa muda de sinal          → mensagem de nivel baixando (uma vez por mudanca)
Cooldown expirado em RISCO  → mensagem repetida (RISING ou STABILIZED conforme taxa)
Retorno entre estados       → mensagem de retorno (ignora cooldown)
```

A estabilizacao e a mudanca de taxa sao eventos unicos — nao repetem ate que o
estado mude e a condicao ocorra novamente.

---

### Variaveis de estado para controle das mensagens

```cpp
bool estabilizacaoReportada  = false; // zerada em toda transicao de estado
bool nivelBaixandoReportado  = false; // zerado quando taxa volta a positiva
float taxaAnterior           = 0.0f;  // detectar mudanca de sinal
```
