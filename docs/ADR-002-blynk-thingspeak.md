# ADR-002 — Divisao de responsabilidades entre Blynk e ThingSpeak

**Status:** Aceito
**Data:** 2025
**Framework:** Arduino (ESP32)

---

## Contexto

O sistema precisa de duas capacidades de monitoramento distintas:

1. **Painel operacional em tempo real:** visualizacao instantanea do estado atual
   (nivel, status, LED virtual) acessivel pelo celular durante um evento.
2. **Historico de dados:** serie temporal de nivel e estado para analise pos-evento
   e relatorio do projeto Mack Robotico.

Uma unica plataforma nao atende bem ambas as necessidades:
- ThingSpeak tem historico longo mas sem app mobile operacional nativo.
- Blynk tem app nativo com widgets em tempo real mas historico limitado no plano gratuito.

---

## Decisao

Adotar **ambas as plataformas com responsabilidades separadas**:

| Plataforma | Responsabilidade | Acionamento |
|-----------|-----------------|-------------|
| **Blynk** | Painel operacional — estado atual em tempo real | V0/V2/V3/V4/V5 a cada leitura valida (~500ms); V1/V6/V7/V8 apenas em mudanca de status |
| **ThingSpeak** | Historico de serie temporal — nivel e estado | A cada ciclo de leitura (respeitando rate limit de 15s) |

Ambas sao acessadas via **HTTP GET** usando `HTTPClient.h` do Arduino framework,
sem bibliotecas proprietarias adicionais. Isso simplifica o build e evita conflitos
de dependencias no PlatformIO.

O Telegram permanece como canal de alerta ativo independente das duas plataformas
— e o unico canal que chega ao usuario sem que ele precise abrir nenhum app.

### Pinos virtuais Blynk

| Virtual Pin | Widget | Dado | Descricao |
|-------------|--------|------|-----------|
| `V0` | Gauge | `dist_cm` (float) | Nivel atual em cm |
| `V1` | LED colorido | estado (0/1/2) | Verde=NORMAL, Amarelo=ATENCAO, Vermelho=RISCO |
| `V2` | Label | texto do estado | "NORMAL" / "ATENCAO" / "RISCO" |
| `V3` | Label | taxa cm/min | "Taxa: +2.3 cm/min" |
| `V4` | Label | projecao | "Risco em ~8 min" / "Estavel" / "Baixando" |
| `V5` | Label | timestamp | "Ultima leitura: 14:32:07" |
| `V6` | LED | WiFi OK | Verde=conectado, Vermelho=offline |
| `V7` | LED | boia OK | Verde=OK, Vermelho=falha |
| `V8` | LED | sensor OK | Verde=OK, Vermelho=falha |

### Campos ThingSpeak

| Field | Dado | Tipo | Descricao |
|-------|------|------|-----------|
| `field1` | `dist_cm` | float | Distancia medida em cm |
| `field2` | `estado` | int | 0=NORMAL, 1=ATENCAO, 2=RISCO |

---

## Consequencias

**Positivas:**
- Blynk cobre o gap de monitoramento mobile em tempo real.
- ThingSpeak cobre o historico longo para relatorio e analise.
- Notificacoes push do Blynk sao complementares ao Telegram — redundancia de canal.
- Sem bibliotecas adicionais: ambos usam `HTTPClient.h` com HTTPS.

**Negativas / trade-offs:**
- Dois tokens para gerenciar no NVS (`BLYNK_TOKEN`, `TS_API_KEY`, `TS_CHANNEL`).
- Rate limit do ThingSpeak: 15s entre escritas no plano gratuito.
- Blynk: 2.000 eventos/dia no plano gratuito — suficiente para ~1 evento a cada 43s
  em operacao continua. Em eventos prolongados pode ser atingido.
- Se WiFi cair, ambas ficam indisponiveis — o Telegram com fila local e o unico
  canal resiliente a desconexao.

**Configuracao no NVS:**

| Chave | Descricao |
|-------|-----------|
| `BLYNK_TOKEN` | Auth token do projeto Blynk |
| `TS_API_KEY` | Write API key do canal ThingSpeak |
| `TS_CHANNEL` | ID numerico do canal ThingSpeak |
