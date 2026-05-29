# Diagrama operacional — flood-monitor ESP32

**Framework:** Arduino via PlatformIO
**Alertas:** Telegram (`@AlertaAlagamentoBot`)
**Painel:** Blynk (operacional) + ThingSpeak (histórico)

```mermaid
flowchart TD
    N01([N01 - Início]) --> N02

    N02["N02 - Inicialização
    Preferences NVS schema v15, WDT, Actuators, Sensors
    WiFi, Cloud Clients config
    Reseta: normalConsec, caminhoD_cnt, boiaFalhaCnt"] --> N03

    N03["N03 - Deep Sleep
    Longo (hcIntervalSec) ou Curto (sleepIntervalSec)
    esp_deep_sleep_start
    RAM resetada no próximo boot"] -->|"GPIO IRQ - ext0 boia
    attachInterrupt CHANGE"| N04
    N03 -->|"timer periódico
    esp_sleep_enable_timer_wakeup"| N05

    N04["N04 - Wake por IRQ (ext0)
    boia ativada"] --> N06

    N05["N05 - Wake por timer
    health check periódico"] --> N07

    N06["N06 - Confirmar Boia
    delay(debounceMs) + digitalRead
    confirma nível LOW"] -->|"sim"| N09
    N06 -->|"não (ruído)"| N03

    N07["N07 - Health Check (timer)
    Conecta WiFi, drena fila TG
    mede dist com ultrassônico"] -->|"dist >= T_WARN (normal)"| N03
    N07 -->|"sem leitura válida"| N08b
    N07 -->|"dist < T_WARN e boia inativa"| N08a
    N07 -->|"dist < T_WARN e boia ativa"| N06

    N08a["N08a - Health: Falha de Boia
    boiaOkFlg=false
    Notifica Telegram, Blynk, ThingSpeak
    → inicia monitoramento (Caminho C)"] --> N10

    N08b["N08b - Health: Falha de Sensor
    Notifica Telegram, Blynk
    3 piscadas LED azul"] --> N03

    N09{"N09 - WiFi OK?
    WiFi.begin, 3 tentativas × 5s
    reconnect não-bloqueante no loop"} -->|"sim"| N10
    N09 -->|"não"| N11

    N10["N10 - Entrada no Monitoramento
    LED amarelo fixo imediatamente
    sm.configure(thresholds)
    Reseta todos os contadores"] --> N12

    N11["N11 - Modo Local (wifiOk=false)
    Mesmo fluxo que N10
    AlertQueue em RAM; drain ao reconectar"] --> N12

    N12["N12 - Leitura ultrassônico
    5 medições por ciclo, mediana das válidas
    CYCLE_INTERVAL=5s
    Salva lastValidDist"] -->|"leitura válida"| N13
    N12 -->|"FALHA_MAX ciclos inválidos
    boia ainda ativa"| N08c

    N08c["N08c - Loop: Falha de Sensor
    sensorOkFlg=false
    LED azul 3 piscadas rápidas
    Notifica Telegram, Blynk"] --> N13

    N13{"N13 - StateMachine::update(dist, boiaAtiva)
    dist < T_CRIT → RISCO
    dist < T_WARN → ATENÇÃO
    dist >= T_WARN+HYST → NORMAL (sensor)
    !boia && dist >= T_WARN-HYST → NORMAL (dual)
    Caminho C: boiaAtiva=true forçado"} --> N13t

    N13t{"Mudou de Estado?"} -->|"Sim"| N13a
    N13t -->|"Não"| N13b

    N13a("Transição — Atualiza Atuadores
    Msg imediata, ignora cooldown
    Escalada: AtençãoEntrada / RiscoEntrada
    Retorno: RetornoNormal / RetornoAtenção")

    N13b("VerificaCD
    Estabilização / NívelBaixando
    Cooldown RISCO e ATENÇÃO")

    N13a --> N13r
    N13b --> N13r

    N13r{"Estado
    atual?"} -->|"NORMAL"| N14
    N13r -->|"ATENÇÃO"| N15
    N13r -->|"RISCO"| N16

    N14["N14 - NORMAL
    LED verde (VRD)
    Blynk e ThingSpeak atualizados"] --> N17

    N15["N15 - ATENÇÃO
    LED amarelo (AML)
    Blynk / ThingSpeak atualizados"] --> N17

    N16["N16 - RISCO
    LED vermelho (VRM) + Relé (Sirene)
    Blynk / ThingSpeak atualizados"] --> N17

    N17{"N17 - Condição de saída?
    [B→C] boia ausente + perigo × boiaFalhaMax → N08d
    Cam. B: boia inativa + NORMAL × 3
    Cam. C: boiaOk=false + NORMAL
    Cam. D: sensorOk=false + boia inativa × 3"} -->|"não"| N12
    N17 -->|"sim"| N18
    N17 -->|"B→C detectado"| N08d

    N08d["N08d - Loop: Falha de Boia (B→C)
    boiaOkFlg=false
    Notifica Telegram, Blynk
    Continua monitoramento como Caminho C"] --> N12

    N18["N18 - Encerrar Monitoramento
    Msg Telegram contextualizada
    Blynk: STANDBY | ThingSpeak: NORMAL
    SleepManager: sleepIntervalSec"] --> N03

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
    class N08a,N08b,N08c,N08d,N16 risk
```

**Notas:**
- Telegram, Blynk e ThingSpeak são condicionais ao WiFi. Alertas físicos (LEDs e sirene) sempre ativos.
- Histerese aplicada somente nas transições de retorno (ADR-003). Escalada é imediata.
- `CYCLE_INTERVAL=5s`. Janela de taxa: 12 leituras × 5s = 60s.
- `BOIA_MAX=6` ciclos (~30s) para declarar falha de boia durante monitoramento ativo (N08d).
- Todas as flags de falha (`boiaOkFlg`, `sensorOkFlg`) são RAM — resetam a cada boot.
- O Caminho B→C (N08d) migra o comportamento de saída para Caminho C sem reiniciar o monitoramento.
