# Diagrama operacional — flood-monitor ESP32

**Framework:** Arduino via PlatformIO
**Alertas:** Telegram (`@AlertaAlagamentoBot`)
**Painel:** Blynk (operacional) + ThingSpeak (historico)

```mermaid
flowchart TD
    N01([N01 - Inicio]) --> N02

    N02["N02 - Inicializacao
    Preferences NVS, WDT, WiFi, sensores"] --> N03

    N03["N03 - Deep Sleep
    LED azul pisca lento
    esp_deep_sleep_start"] -->|"GPIO IRQ - boia
    attachInterrupt CHANGE"| N04
    N03 -->|"timer periodico
    esp_sleep_enable_timer_wakeup"| N05

    N04["N04 - Wake por IRQ
    boia ativada"] --> N06

    N05["N05 - Wake por timer
    health check periodico"] --> N07

    N06["N06 - Debounce
    200ms por software
    digitalRead confirma"] --> N09

    N07["N07 - Health Check
    WDT reset, WiFi status, sensores
    mede dist com ultrassonico
    cruza dist com estado da boia"] -->|"dist > T_WARN"| N03
    N07 -->|"falha hardware"| N08
    N07 -->|"dist < T_WARN e boia inativa"| N08
    N07 -->|"dist < T_WARN e boia ativa
    IRQ nao detectado"| N09

    N08["N08 - Falha de sistema
    LED azul pisca rapido
    log Serial"] --> N03

    N09{"N09 - WiFi OK?
    WiFi.begin uma vez
    WiFi.reconnect 2x retry"} -->|"sim"| N10
    N09 -->|"nao"| N11

    N10["N10 - MONITORANDO com WiFi
    LED verde + azul fixo
    Telegram: sistema ativo
    Blynk: painel atualizado"] --> N12

    N11["N11 - MODO LOCAL
    LED azul pisca rapido
    alertas fisicos apenas
    AlertQueue em RAM"] --> N12

    N12["N12 - Leitura ultrassonico
    5 medicoes por ciclo
    mediana das validas
    contador de falhas consecutivas"] -->|"leitura valida"| N13
    N12 -->|"SENSOR_FALHA_MAX ciclos invalidos
    boia ainda ativa"| N08

    N13{"N13 - Nivel da agua?
    StateMachine::update(dist)
    compara dist com T_WARN e T_CRIT"} -->|"dist > T_WARN"| N14
    N13 -->|"dist < T_WARN"| N15
    N13 -->|"dist < T_CRIT"| N16

    N14["N14 - NORMAL
    LED verde
    ThingSpeak: serie temporal
    Blynk: gauge e LED virtual"] --> N17

    N15["N15 - ATENCAO
    LED amarelo
    Telegram cooldown 60s*
    ThingSpeak: serie temporal
    Blynk: push + painel"] --> N17

    N16["N16 - RISCO
    LED vermelho
    Sirene via rele
    Telegram urgente cooldown override*
    ThingSpeak: serie temporal
    Blynk: push + painel"] --> N17

    N17{"N17 - Boia ainda ativa?
    digitalRead GPIO_BOIA"} -->|"sim"| N12
    N17 -->|"nao"| N03

    classDef neu  fill:#F1EFE8,stroke:#888780,color:#2C2C2A
    classDef teal fill:#E1F5EE,stroke:#0F6E56,color:#04342C
    classDef blue fill:#E6F1FB,stroke:#185FA5,color:#042C53
    classDef ok   fill:#EAF3DE,stroke:#3B6D11,color:#173404
    classDef warn fill:#FAEEDA,stroke:#854F0B,color:#412402
    classDef risk fill:#FCEBEB,stroke:#A32D2D,color:#501313

    class N01,N02,N03,N05,N07,N09,N13,N17 neu
    class N04,N06,N10 teal
    class N11,N12 blue
    class N14 ok
    class N15 warn
    class N08,N16 risk
```

* Telegram e plataformas de dashboard (Blynk e ThingSpeak) sao condicionais ao WiFi.
Alertas fisicos (LEDs e sirene) sempre ativos independente de conectividade.
Histerese H aplicada somente nas transicoes de retorno (ver ADR-003).
Escalada ignora cooldown restante (ver ADR-005).
A boia e o unico gatilho para entrar em modo de monitoramento ativo via IRQ.
Se o health check periodico (N07) detectar dist < T_WARN com boia inativa,
tratar como falha tecnica da boia — agua subiu mas o IRQ nao foi disparado.
