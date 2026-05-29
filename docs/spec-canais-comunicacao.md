# Especificacao dos canais de comunicacao

**Canais:** Telegram, Blynk, ThingSpeak
**Framework:** Arduino via PlatformIO
**Bot:** `@AlertaAlagamentoBot`

---

## ThingSpeak — historico de serie temporal

Envia a cada 15s (rate limit do plano gratuito). Unico proposito: registrar
o historico da altura da agua ao longo do tempo.

| Field | Dado | Tipo | Descricao |
|-------|------|------|-----------|
| `field1` | `altura_cm` | float | Altura da agua em cm — `DIST_MAX - dist_cm` |

O grafico de `field1` ao longo do tempo mostra a curva do nivel subindo e
baixando durante o evento. Nenhum outro dado e enviado ao ThingSpeak.

---

## Blynk — painel operacional do morador

O morador abre o app para ver o estado atual enquanto esta longe da regiao.
Documentacao completa em `docs/spec-blynk-dashboard.md`.

### Pinos virtuais

| Virtual Pin | Widget | Dado | Descricao |
|-------------|--------|------|-----------|
| `V0` | Gauge | `altura_cm` (float) | Altura da agua em cm — `DIST_MAX - dist_cm` |
| `V2` | Gauge | risco (0/50/100) | NORMAL=0, ATENCAO=50, RISCO=100 |
| `V4` | Label | texto direcional | "Subindo X.Xcm/min \| Risco em Xmin", "Baixando", "Estavel" |
| `V7` | LED | saude da boia | 255=OK, 0=falha tecnica detectada (Caminho C) |
| `V8` | LED | saude do sensor | 255=OK, 0=falha tecnica detectada (Caminho D / N08c) |

### Atualizacao dos pinos

Divididos em dois grupos — ver `spec-blynk-dashboard.md` para detalhes completos:

- **Grupo dados (V0, V4):** send-on-change com heartbeat adaptativo por estado
  (NORMAL=60s/1.0cm, ATENCAO=30s/0.5cm, RISCO=20s/0.3cm). Envio imediato em transicoes.
- **Grupo status (V2, V7, V8):** event-driven — so envia quando o valor muda.

---

## Telegram — alertas e projecoes inteligentes

### Janela deslizante para calculo de taxa

```cpp
#define JANELA_LEITURAS     12    // 12 x 5000ms = 60s de historico (CYCLE_INTERVAL=5s)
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

Todas as mensagens reportam `altura_cm = DIST_MAX - dist_cm` (altura real da
agua, nao a distancia bruta do sensor). Nenhuma mensagem e enviada em estado NORMAL.

#### Entrada em ATENCAO

```
⚠️ ATENCAO: Nivel em {altura}cm e subindo ({taxa:.1f} cm/min).
Risco em ~{min} min se a taxa se mantiver.
```

Se taxa nao disponivel ainda (janela incompleta):
```
⚠️ ATENCAO: Nivel em {altura}cm. Calculando taxa...
```

#### Estabilizacao em ATENCAO

```
📊 Nivel estabilizado em {altura}cm na zona de atencao.
Taxa atual: {taxa:.1f} cm/min. Monitorando.
```

#### Entrada em RISCO

```
🚨 RISCO: Nivel critico em {altura}cm ({taxa:.1f} cm/min).
Sirene ativada. Considere evacuar a area.
```

#### Nivel subindo em RISCO

Repetido a cada cooldown expirado enquanto taxa positiva:
```
🚨 RISCO CRESCENTE: Nivel em {altura}cm, ainda subindo ({taxa:.1f} cm/min).
Evacue a area imediatamente.
```

#### Estabilizacao em RISCO

```
⚠️ Nivel estabilizado na zona critica em {altura}cm.
Taxa: {taxa:.1f} cm/min. Sirene permanece ativa. Fique alerta.
```

#### Nivel comecando a baixar (em qualquer estado elevado)

Disparado quando taxa muda de positiva para negativa apos janela estavel:
```
📉 Nivel comecando a baixar. Atual: {altura}cm. Taxa: {taxa:.1f} cm/min.
Monitorando estabilizacao.
```

#### Retorno de RISCO para ATENCAO

```
✅ Nivel retornou a zona de atencao ({altura}cm). Sirene desligada.
Ainda acima do normal — monitoramento continua.
```

#### Retorno para NORMAL

```
✅ TUDO CERTO: Nivel voltou ao normal ({altura}cm).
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
