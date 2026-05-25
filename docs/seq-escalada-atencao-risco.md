# Diagrama de sequencia — Escalada de ATENCAO para RISCO

**Cenario:** Sistema em NORMAL com WiFi conectado. Nivel sobe progressivamente,
cruzando T_WARN (atencao) e depois T_CRIT (risco) durante uma chuva intensa.

**Framework:** Arduino — `HTTPClient.h`, `millis()`, `Preferences.h`

**Por que esse cenario importa:** Testa o comportamento do cooldown de alertas
quando ha duas transicoes rapidas em sequencia. Regra adotada: escaladas ignoram
o cooldown restante e disparam imediatamente; cooldown reinicia a cada transicao.

---

```mermaid
sequenceDiagram
    participant ESP as ESP32 (loop)
    participant SM as StateMachine
    participant SENS as JSN-SR04T
    participant ACT as Atuadores
    participant CD as Cooldown (millis)
    participant TG as Telegram (@AlertaAlagamentoBot)
    participant BL as Blynk
    participant TS as ThingSpeak

    Note over ESP: estado: NORMAL — WiFi OK

    loop leitura a cada 500ms
        ESP->>SENS: pulseIn(GPIO_ECHO, HIGH, 30000)
        SENS-->>ESP: dist = 58cm (normal)
        ESP->>SM: sm.update(58)
        SM-->>ESP: NORMAL
    end

    Note over ESP: dist cai para 47cm
    ESP->>SM: sm.update(47)
    SM-->>ESP: ATENCAO (47 < T_WARN=50)

    ESP->>ACT: LED amarelo ON
    ESP->>CD: lastAlert = millis()
    ESP->>TG: POST sendMessage "⚠️ ATENCAO: Nivel em 47cm e subindo (2.1 cm/min). Risco em ~8 min se a taxa se mantiver."
    TG-->>ESP: HTTP 200
    ESP->>BL: GET /update?token=...&v1=ATENCAO
    BL-->>ESP: HTTP 200
    ESP->>TS: GET /update?api_key=...&field1=47&field2=1
    TS-->>ESP: HTTP 200

    loop leitura continua em ATENCAO
        ESP->>SENS: pulseIn
        SENS-->>ESP: dist = 43cm (ainda ATENCAO)
        Note over CD: cooldown ativo (< 60s)
        Note over ESP: sem novo alerta Telegram
        ESP->>TS: envia a cada 15s (rate limit)
    end

    Note over ESP: dist cai para 27cm
    ESP->>SM: sm.update(27)
    SM-->>ESP: RISCO (27 < T_CRIT=30)

    Note over ESP: escalada — ignora cooldown restante
    ESP->>ACT: LED vermelho ON + rele sirene ON
    ESP->>TG: POST sendMessage "🚨 RISCO: Nivel critico em 27cm (3.4 cm/min). Sirene ativada. Considere evacuar a area."
    TG-->>ESP: HTTP 200
    ESP->>BL: GET /update?token=...&v1=RISCO
    BL-->>ESP: HTTP 200
    ESP->>TS: GET /update?api_key=...&field1=27&field2=2
    TS-->>ESP: HTTP 200
    ESP->>CD: lastAlert = millis()

    loop leitura continua em RISCO
        ESP->>SENS: pulseIn
        SENS-->>ESP: dist = 25cm
        alt cooldown expirado (> 60s)
            ESP->>TG: POST "🚨 RISCO CRESCENTE: Nivel em 25cm, ainda subindo (2.8 cm/min). Evacue a area imediatamente."
            TG-->>ESP: HTTP 200
            ESP->>CD: lastAlert = millis()
        else cooldown ativo
            Note over ESP: sem novo alerta
        end
        ESP->>TS: envia a cada 15s
    end

    Note over ESP: dist sobe para 34cm (> T_CRIT+HYST = 30+3 = 33)
    ESP->>SM: sm.update(34)
    SM-->>ESP: ATENCAO (histerese satisfeita)

    ESP->>ACT: rele sirene OFF, LED vermelho OFF, LED amarelo ON
    ESP->>TG: POST "✅ Nivel retornou a zona de atencao (34cm). Sirene desligada. Ainda acima do normal — monitoramento continua."
    TG-->>ESP: HTTP 200
```

---

## Notas de implementacao

- O override de cooldown na escalada e uma regra de seguranca: nunca suprimir alerta
  de severidade maior por causa de cooldown iniciado em severidade menor.
- Nas notificacoes repetidas em RISCO, incluir o `millis()` ou tempo decorrido
  para distinguir do alerta inicial.
- O `ThingSpeak.send()` usa seu proprio rate limit interno (15s) independente do
  cooldown de alertas Telegram.
- A sirene so desliga quando a histerese de T_CRIT for satisfeita — nao basta o nivel
  subir de 27 para 31cm; precisa superar 33cm (T_CRIT + HYST), por exemplo 34cm.
