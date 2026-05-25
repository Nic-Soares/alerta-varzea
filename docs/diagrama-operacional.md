# Diagrama operacional — flood-monitor ESP32

**Framework:** Arduino via PlatformIO
**Alertas:** Telegram (`@AlertaAlagamentoBot`)
**Painel:** Blynk (operacional) + ThingSpeak (historico)

```mermaid
flowchart TD
    N01([N01 - Inicio]) --> N02

    N02["N02 - Inicializacao
    Preferences NVS, WDT, Actuators, Sensors
    WiFi, Cloud Clients config"] --> N03

    N03["N03 - Deep Sleep
    Longo (hcIntervalSec) ou Curto (sleepIntervalSec)
    esp_deep_sleep_start"] -->|"GPIO IRQ - ext0 boia
    attachInterrupt CHANGE"| N04
    N03 -->|"timer periodico
    esp_sleep_enable_timer_wakeup"| N05

    N04["N04 - Wake por IRQ (ext0)
    boia ativada"] --> N06

    N05["N05 - Wake por timer
    health check periodico"] --> N07

    N06["N06 - Confirmar Boia
    Debounce software
    digitalRead confirma"] -->|"sim"| N09
    N06 -->|"nao (alarme falso)"| N03

    N07["N07 - Health Check (timer)
    Conecta WiFi, drena fila TG
    mede dist com ultrassonico"] -->|"dist > T_WARN"| N03
    N07 -->|"falha tecnica sensor (nao mediu)"| N08b
    N07 -->|"dist < T_WARN e boia inativa (falha boia)"| N08a
    N07 -->|"dist < T_WARN e boia ativa (alarme silencioso)"| N06

    N08a["N08a - Health: Falha de Boia
    LED azul continuo rapido
    Notifica Telegram e Blynk"] --> N03
    
    N08b["N08b - Health: Falha de Sensor
    LED azul dupla rafada
    Notifica Telegram e Blynk"] --> N03

    N09{"N09 - WiFi OK?
    WiFi.begin uma vez
    for loop ate 3 retries (15s max)"} -->|"sim"| N10
    N09 -->|"nao"| N11

    N10["N10 - MONITORANDO com WiFi
    Actuators: AZL fixo (WiFi OK)
    Telegram: sistema ativo
    ThingSpeak/Blynk: NORMAL inicial"] --> N12

    N11["N11 - MODO LOCAL
    Actuators: AZL piscando
    AlertQueue em RAM (via retry timer)"] --> N12

    N12["N12 - Leitura ultrassonico
    5 medicoes por ciclo (max 10)
    mediana das validas, esp_task_wdt_reset
    atualiza WDT, tenta WiFi reconnect se caiu"] -->|"leitura valida"| N13
    N12 -->|"FALHA_MAX ciclos invalidos
    boia ainda ativa"| N08c

    N08c["N08c - Loop: Falha de Sensor
    LED azul piscando
    Notifica Telegram e Blynk"] --> N13

    N13{"N13 - StateMachine::update
    Atualiza Estado c/ (dist)
    compara dist vs T_WARN e T_CRIT c/ HYST
    calcula taxa e projeta minutos"} --> N13t

    N13t{"Mudou de Estado?"} -->|"Sim"| N13a
    N13t -->|"Nao"| N13b

    N13a("Transicao — Atualiza Atuadores
    Msg imediata, ignora cooldown restante
    Escalada: AtencaoEntrada / RiscoEntrada
    Retorno: RetornoNormal / RetornoAtencao")

    N13b("VerificaCD
    Estabilizacao / NivelBaixando
    Cooldown RISCO e ATENCAO")

    N13a --> N13r
    N13b --> N13r

    N13r{"Estado<br>atual?"} -->|"NORMAL"| N14
    N13r -->|"ATENCAO"| N15
    N13r -->|"RISCO"| N16

    N14["N14 - NORMAL
    LED verde (VRD)
    Blynk e ThingSpeak atualizados"] --> N17

    N15["N15 - ATENCAO
    LED amarelo (AML)
    Blynk / ThingSpeak atualizados"] --> N17

    N16["N16 - RISCO
    LED vermelho (VRM) + Rele (Sirene)
    Blynk / ThingSpeak atualizados"] --> N17

    N17{"N17 - Boia ainda ativa?
    digitalRead GPIO_BOIA final de ciclo"} -->|"sim"| N12
    N17 -->|"nao"| N18
    
    N18["N18 - Encerrar Monitoramento
    MsgTelegram: Monitoramento encerrado
    Painel Blynk e ThingSpeak para NORMAL"] --> N03

    classDef neu  fill:#F1EFE8,stroke:#888780,color:#2C2C2A
    classDef teal fill:#E1F5EE,stroke:#0F6E56,color:#04342C
    classDef blue fill:#E6F1FB,stroke:#185FA5,color:#042C53
    classDef ok   fill:#EAF3DE,stroke:#3B6D11,color:#173404
    classDef warn fill:#FAEEDA,stroke:#854F0B,color:#412402
    classDef risk fill:#FCEBEB,stroke:#A32D2D,color:#501313

    class N01,N02,N03,N05,N07,N09,N13,N13t,N13r,N17 neu
    class N04,N06,N10,N13a teal
    class N11,N12,N13b,N18 blue
    class N14 ok
    class N15 warn
    class N08a,N08b,N08c,N16 risk
```

* Telegram e plataformas de dashboard (Blynk e ThingSpeak) sao condicionais ao WiFi.
Alertas fisicos (LEDs e sirene) sempre ativos independente de conectividade.
Histerese H aplicada somente nas transicoes de retorno (ver ADR-003).
Escalada ignora cooldown restante (ver ADR-005).
Cooldown ALERT_CD ativo em estado persistente para RISCO e ATENCAO (ver VerificaCD / N13b).
A boia e o unico gatilho para entrar em modo de monitoramento ativo via IRQ.
Self-test de LEDs executado apenas em power-on/reset (WAKEUP_UNDEFINED). Wake por IRQ ext0 vai direto para N06.
Se o health check periodico (N07) detectar dist < T_WARN com boia inativa,
tratar como falha tecnica da boia — agua subiu mas o IRQ nao foi disparado.
