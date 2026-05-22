# ADR-005 — Telegram Bot API em vez de CallMeBot (WhatsApp)

**Status:** Aceito
**Data:** 2025

---

## Contexto

O sistema precisa de um canal de alerta remoto que funcione mesmo quando o usuario
nao esta com nenhum app de monitoramento aberto. Duas opcoes foram avaliadas:

**CallMeBot (WhatsApp)**
- API nao oficial; opera via numero espanhol fixo (+34 644 99 26 98).
- Autenticacao por API key enviada em texto plano na URL via HTTP GET.
- Rate limit: 1 mensagem a cada 15 segundos — falha silenciosa se ultrapassado.
- Sem SLA; sem suporte; sem garantia de continuidade do servico.
- Ja utilizado no Lab 6 (disciplina CE&E) — familiaridade com o time.
- Risco real: se o numero for banido pelo WhatsApp ou o servico encerrar,
  o canal de alerta do sistema para de funcionar sem aviso.

**Telegram Bot API**
- API oficial e documentada: `https://api.telegram.org/bot{TOKEN}/sendMessage`
- Rate limit: 30 mensagens por segundo — sem restricao pratica para esse projeto.
- Autenticacao por Bearer token HTTPS — nao exposto em URL plaintext.
- Sem dependencia de numero de terceiro; o bot e proprio do projeto.
- Bot criado via @BotFather em menos de 2 minutos.
- Entrega confiavel com retorno HTTP claro em caso de falha.

O CallMeBot foi usado com sucesso no Lab 6 e e familiar para o time. Porem, a
decisao de usar o Telegram para o projeto de extensao foi tomada considerando
confiabilidade de longo prazo e qualidade da API.

---

## Decisao

Adotar **Telegram Bot API** como canal de alertas remotos.

Bot criado: `@AlertaAlagamentoBot`
Endpoint: `POST https://api.telegram.org/bot{TOKEN}/sendMessage`

```cpp
// Exemplo de requisicao (HTTPClient.h Arduino)
HTTPClient http;
http.begin("https://api.telegram.org/bot" + token + "/sendMessage");
http.addHeader("Content-Type", "application/json");
String body = "{\"chat_id\":\"" + chatId + "\",\"text\":\"" + msg + "\"}";
int code = http.POST(body);
```

Credenciais armazenadas no NVS:
- `TG_TOKEN`: token do bot (obtido via @BotFather)
- `TG_CHAT_ID`: ID da conversa do destinatario (obtido via `getUpdates`)

---

## Consequencias

**Positivas:**
- API oficial com uptime e SLA reais — sem risco de encerramento surpresa.
- Rate limit de 30 msg/s e completamente adequado para um sistema de alerta.
- Retorno HTTP com codigo de erro significativo — falhas sao detectaveis.
- Token e chat_id no NVS: credenciais nunca no codigo-fonte.
- Fila de alertas pendentes (AlertQueue) drena para o Telegram quando WiFi volta,
  sem limitacao de frequencia relevante.

**Negativas / trade-offs:**
- Requer Telegram instalado no celular do destinatario (nao e WhatsApp).
- Para um projeto academico, isso nao e impedimento.
- Configuracao inicial levemente mais complexa que o CallMeBot (criar bot, obter
  chat_id via getUpdates) — custo unico de setup.

**Registro de configuracao inicial:**
- Bot criado via @BotFather em: 2025
- Username: @AlertaAlagamentoBot
- Chat ID do responsavel tecnico: armazenado no NVS (nao registrado neste documento)
