# Diagrama de sequencia — Reconexao WiFi com fila de alertas pendentes

**Cenario:** Sistema em NORMAL com WiFi. A rede cai no meio de um evento. O nivel
sobe para ATENCAO e depois RISCO enquanto offline. Quando a conexao volta, os
alertas acumulados sao enviados na ordem correta.

**Framework:** Arduino — `WiFi.h`, `HTTPClient.h`, `AlertQueue` (RAM circular)

**Por que esse cenario importa:** Em eventos de enchente real, a rede frequentemente
falha junto com a energia. Os alertas mais criticos nao podem se perder.

---

```mermaid
sequenceDiagram
    participant ESP as ESP32 (loop)
    participant WIFI as WiFi.h
    participant Q as AlertQueue (RAM)
    participant LED as LED Azul
    participant ACT as Alertas fisicos
    participant TG as Telegram
    participant BL as Blynk

    Note over ESP: estado: NORMAL — WiFi conectado
    ESP->>LED: digitalWrite HIGH (fixo)

    WIFI->>ESP: WiFi.status() != WL_CONNECTED
    ESP->>ESP: wifiOK = false
    ESP->>LED: piscar rapido (toggle 100ms)
    Note over ESP: MODO LOCAL — alertas fisicos continuam

    Note over ESP: nivel sobe — dist < T_WARN
    ESP->>ACT: LED amarelo ON
    ESP->>Q: push(ATENCAO, 46cm, millis())
    Note over Q: fila: [ATENCAO@T+0s]

    Note over ESP: WiFi ainda offline — 2 min depois
    Note over ESP: nivel continua subindo — dist < T_CRIT
    ESP->>ACT: LED vermelho ON, rele sirene ON
    ESP->>Q: push(RISCO, 28cm, millis())
    Note over Q: fila: [ATENCAO@T+0s, RISCO@T+120s]

    Note over ESP: health check periodico — tenta reconectar
    ESP->>WIFI: WiFi.reconnect()
    Note over WIFI: aguarda 5s
    WIFI-->>ESP: WL_CONNECTED
    ESP->>ESP: wifiOK = true
    ESP->>LED: digitalWrite HIGH (fixo)
    ESP->>BL: GET /update?token=...&v1=NORMAL (retoma painel)

    Note over ESP: drena fila de alertas

    loop enquanto AlertQueue nao estiver vazia
        ESP->>Q: q.pop(pa)
        Q-->>ESP: {ATENCAO, 46cm, T+0s}
        ESP->>TG: POST sendMessage "⚠️ WARNING [T+0s]: Water level at 46cm and rising."
        TG-->>ESP: HTTP 200
        ESP->>ESP: delay(1000) — intervalo entre msgs
        ESP->>Q: q.pop(pa)
        Q-->>ESP: {RISCO, 28cm, T+120s}
        ESP->>TG: POST sendMessage "🚨 CRITICAL [T+120s]: Water level reached 28cm. Siren on."
        TG-->>ESP: HTTP 200
    end

    Note over Q: fila vazia
    Note over ESP: retoma operacao normal — estado atual: RISCO
```

---

## Notas de implementacao

- A `AlertQueue` e uma fila circular em RAM com tamanho maximo de 20 entradas
  (`ALERT_QUEUE_MAX_SIZE` em `Config.h`). Se a fila estiver cheia ao tentar inserir,
  o item mais antigo e descartado automaticamente.
- O timestamp usa `millis()` — e relativo ao boot, nao ao tempo real. Isso e
  suficiente para ordenacao e para o texto da mensagem Telegram.
- O intervalo de 1s entre mensagens ao drenar a fila e conservador; o Telegram
  suporta 30 msg/s, mas 1s evita qualquer possibilidade de rate limiting em
  situacoes de reconexao com fila grande.
- A reconexao WiFi nao bloqueia o `loop()` principal. `WiFi.reconnect()` e chamado
  de forma nao-bloqueante verificando `WiFi.status()` no proximo ciclo.
- O ThingSpeak nao recebe historico retroativo da fila — apenas o estado atual ao
  reconectar. O gap sera visivel no grafico de serie temporal.

```cpp
// Estrutura da fila (AlertQueue.h)
struct PendingAlert {
    SystemState state;
    float       dist_cm;
    unsigned long ts_ms;  // millis() no momento do evento
};
```
