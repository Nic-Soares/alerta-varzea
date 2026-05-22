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
| **Blynk** | Painel operacional — estado atual em tempo real | A cada mudanca de estado e em intervalos via `HC_INTERVAL` |
| **ThingSpeak** | Historico de serie temporal — nivel e estado | A cada ciclo de leitura (respeitando rate limit de 15s) |

Ambas sao acessadas via **HTTP GET** usando `HTTPClient.h` do Arduino framework,
sem bibliotecas proprietarias adicionais. Isso simplifica o build e evita conflitos
de dependencias no PlatformIO.

O Telegram permanece como canal de alerta ativo independente das duas plataformas
— e o unico canal que chega ao usuario sem que ele precise abrir nenhum app.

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
