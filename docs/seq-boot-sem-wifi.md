# Diagrama de sequencia — Boot sem WiFi disponivel

**Cenario:** O ESP32 inicializa normalmente, mas a rede WiFi nao esta acessivel.
O sistema deve continuar operando em modo local, com alertas fisicos funcionais.

**Framework:** Arduino — `WiFi.h`, `Preferences.h`, `setup()`/`loop()`

**Por que esse cenario importa:** Em eventos de enchente, a infraestrutura de rede
frequentemente falha junto com a energia eletrica. O sistema nao pode depender de
conectividade para ser util.

---

```mermaid
sequenceDiagram
    participant ESP as ESP32 (Arduino)
    participant PREFS as Preferences (NVS)
    participant SENS as Sensores (boia + JSN-SR04T)
    participant WIFI as WiFi.h
    participant LED as LED Azul
    participant LOG as Serial

    Note over ESP: reboot ou wake do deep sleep

    ESP->>PREFS: prefs.begin("flood-cfg", true)
    PREFS-->>ESP: T_WARN, T_CRIT, HYST, DEBOUNCE_MS, HC_INTERVAL
    PREFS-->>ESP: TG_TOKEN, TG_CHAT_ID, WIFI_SSID, WIFI_PASS

    ESP->>ESP: esp_task_wdt_add(NULL)
    Note over ESP: WDT registrado

    ESP->>SENS: pinMode(GPIO_BOIA, INPUT_PULLUP)
    ESP->>SENS: pinMode(GPIO_TRIG, OUTPUT) / pinMode(GPIO_ECHO, INPUT)
    ESP->>SENS: attachInterrupt(GPIO_BOIA, onBoiaISR, CHANGE)
    SENS-->>ESP: GPIOs prontos

    ESP->>LED: digitalWrite(GPIO_LED_AZUL, HIGH)
    Note over LED: LED azul ON durante boot

    ESP->>WIFI: WiFi.begin(SSID, PASS) — tentativa 1/3
    Note over WIFI: aguarda 5s
    WIFI-->>ESP: WL_DISCONNECTED
    ESP->>LOG: Serial.println("WiFi tentativa 1/3 falhou")

    ESP->>WIFI: WiFi.begin(SSID, PASS) — tentativa 2/3
    Note over WIFI: aguarda 5s
    WIFI-->>ESP: WL_DISCONNECTED

    ESP->>WIFI: WiFi.begin(SSID, PASS) — tentativa 3/3
    Note over WIFI: aguarda 5s
    WIFI-->>ESP: WL_DISCONNECTED

    ESP->>LOG: Serial.println("MODO LOCAL ativo")
    ESP->>ESP: wifiOK = false

    loop LED azul pisca rapido (100ms)
        ESP->>LED: digitalWrite toggle
    end

    Note over ESP: Entra em loop() — aguarda IRQ da boia
    Note over ESP: alertas fisicos (LEDs + sirene) totalmente funcionais
    Note over ESP: Telegram e Blynk e ThingSpeak desabilitados
    Note over ESP: AlertQueue armazena alertas para envio posterior
```

---

## Notas de implementacao

- A flag `wifiOK` deve ser verificada antes de qualquer `HTTPClient.GET()` ou
  `HTTPClient.POST()` para evitar bloqueio do `loop()`.
- A reconexao WiFi e tentada em background a cada `HC_INTERVAL` segundos,
  usando `WiFi.reconnect()` e verificando `WiFi.status() == WL_CONNECTED`.
- O `Serial` e o unico canal de diagnostico disponivel sem WiFi. Manter
  `Serial.begin(115200)` ativo em desenvolvimento.
- Os alertas gerados offline ficam na `AlertQueue` (fila circular em RAM,
  max 20 entradas). Quando WiFi reconectar, a fila e drenada para o Telegram
  respeitando o intervalo minimo entre mensagens.
