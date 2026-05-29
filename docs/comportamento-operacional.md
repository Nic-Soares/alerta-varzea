# Comportamento Operacional — ESP32 Flood Monitor

## Visão Geral

O sistema utiliza dois sensores complementares para detecção de alagamento:

- **Boia** — sensor de presença de água, responsável por acordar o ESP32 via interrupção de hardware (`ext0`) e confirmar presença de água junto ao sensor.
- **Sensor Ultrassônico** — árbitro de nível, responsável por confirmar zonas de ATENÇÃO e RISCO durante o monitoramento contínuo.

Nenhum sensor sobrepõe o outro. Toda transição de estado relevante exige que ambos concordem ou que haja contexto suficiente para operar em modo degradado.

---

## LEDs de Sinalização

| LED | Cor | Função |
|-----|-----|--------|
| LED 1 | Verde | Status NORMAL — acende fixo |
| LED 2 | Amarelo | Status ATENÇÃO — acende fixo |
| LED 3 | Vermelho | Status RISCO — acende fixo |
| LED 4 | Sistema | Sinaliza funcionamento e erros técnicos |

### Padrões do LED Sistema

| Situação | Padrão |
|----------|--------|
| Operação normal | 1 piscada lenta periódica |
| Erro técnico — falha de boia | 2 piscadas rápidas repetidas |
| Erro técnico — falha de sensor | 3 piscadas rápidas repetidas |

---

## Lógica de Transição ATENÇÃO → NORMAL

A saída do estado ATENÇÃO requer confirmação de pelo menos um dos critérios abaixo:

| Critério | Condição |
|----------|----------|
| Sensor sozinho | `dist >= T_WARN + HYST` (padrão: ≥ 17.5cm) |
| Boia + sensor (zona de transição) | `!boiaAtiva && dist >= T_WARN - HYST` (padrão: ≥ 16.5cm) |

O segundo critério captura o cenário de recessão natural: a boia desativa quando a água recua abaixo do seu ponto de acionamento (~16cm) e o sensor confirma que o nível está na zona de fronteira. Nesse caso ambos concordam que a água está recuando — a transição é segura.

**Quando a boia está em modo suspeito (Caminho C):** o parâmetro de boia é ignorado na StateMachine. Apenas o critério sensor sozinho se aplica.

---

## Caminhos Operacionais

### Caminho A — Health Check Saudável (mais comum)

**Condição de entrada:** Wake periódico (timer 60s), boia inativa, sensor em zona normal (`dist >= T_WARN`).

- Sistema acorda, lê boia e sensor
- Confirma funcionamento normal
- LED Verde fixo, LED Sistema 1 piscada lenta
- Notifica canais (Blynk, ThingSpeak) com status OK
- Retorna ao Deep Sleep

---

### Caminho B — Alagamento Confirmado (saudável)

**Condição de entrada:** Boia ativa (wake via `ext0`), sensor valida zona de ATENÇÃO.

- Entra em modo ATENÇÃO automático
- LED Amarelo fixo, LED Sistema 1 piscada lenta
- Inicia monitoramento contínuo
- Durante o loop, o sensor ultrassônico pode escalar para RISCO:
  - LED Vermelho fixo substitui o Amarelo
  - LED Sistema mantém 1 piscada lenta (sem erro técnico)
- **Condição de saída:** boia desativa E (sensor retorna à zona normal OU boia+sensor confirmam zona de transição) — 3 ciclos consecutivos confirmando antes de encerrar
- Ao encerrar: notifica canais, retorna ao Deep Sleep

**Transição B→C durante monitoramento:** Se a boia desativar enquanto o sensor ainda indica ATENÇÃO ou RISCO **e fora da zona de transição** (`dist < T_WARN - HYST`), após `BOIA_MAX` ciclos consecutivos o sistema declara falha de boia e migra para Caminho C automaticamente.

---

### Caminho C — Falha de Boia (erro técnico)

**Condição de entrada:**
- Wake periódico, boia inativa, sensor detecta zona de ATENÇÃO ou RISCO (`dist < T_WARN`), **ou**
- Detecção durante monitoramento ativo (B→C): boia desativa com sensor claramente em zona de perigo por `BOIA_MAX` ciclos consecutivos

- Sistema reporta falha técnica de boia (Telegram, Blynk, ThingSpeak)
- Entra em monitoramento contínuo com sensor como árbitro exclusivo
- LED Amarelo fixo, LED Sistema 2 piscadas rápidas
- Boia ignorada para transições de estado (suspeita de falha)
- Durante o loop, o sensor pode escalar para RISCO:
  - LED Vermelho fixo substitui o Amarelo
  - LED Sistema mantém 2 piscadas rápidas (erro técnico persiste)
- Se boia reativar: sistema informa mas continua ignorando-a
- **Condição de saída:** sensor retorna à zona normal (`dist >= T_WARN + HYST`) — boia ignorada
- **Reset:** flags limpam no próximo boot (deep sleep reseta RAM)
- Ao encerrar: notifica canais, retorna ao Deep Sleep

---

### Caminho D — Falha de Sensor (erro técnico, modo degradado)

**Condição de entrada:** Wake por boia ativa (`ext0`), sensor reporta zona normal (`dist >= T_WARN`) por `SENSOR_MAX` ciclos consecutivos — sensor não corresponde à boia.

- Sistema reporta falha técnica de sensor (Telegram, Blynk, ThingSpeak)
- Entra em modo degradado: boia como único indicador de presença
- LED Amarelo fixo, LED Sistema 3 piscadas rápidas
- Escalada para RISCO **impossibilitada** — sensor não é confiável
- Loop reporta periodicamente status de ATENÇÃO baseado na boia

**Recuperação automática:** Se durante o modo degradado o sensor passar a reportar zona de ATENÇÃO ou RISCO de forma coerente com a boia ativa, o sistema migra para Caminho B. O evento é registrado como falha intermitente nos canais.

**Condição de saída:** boia desativa (sensor suspeito é ignorado para saída).

---

## Tabela Resumo

| Caminho | Boia wake | Sensor wake | Detecção | LED Verde | LED Amarelo | LED Vermelho | LED Sistema |
|---------|-----------|-------------|----------|-----------|-------------|--------------|-------------|
| A | OFF | NORMAL | Normal | Fixo | OFF | OFF | 1 piscada lenta |
| B | ON | ATENÇÃO | Atenção | OFF | Fixo | OFF | 1 piscada lenta |
| B→RISCO | ON | RISCO (no loop) | Risco | OFF | OFF | Fixo | 1 piscada lenta |
| B→C | ON→OFF | ATENÇÃO/RISCO | Erro boia | OFF | Fixo | OFF | 2 piscadas rápidas |
| C | OFF | ATENÇÃO/RISCO | Erro boia | OFF | Fixo | OFF | 2 piscadas rápidas |
| C→RISCO | OFF | RISCO (no loop) | Erro boia + Risco | OFF | OFF | Fixo | 2 piscadas rápidas |
| D | ON | NORMAL | Erro sensor | OFF | Fixo | OFF | 3 piscadas rápidas |

---

## Notas

- A escalada de ATENÇÃO para RISCO acontece **dentro do loop contínuo**, não no momento do wake.
- O Health Check periódico ocorre a cada **60s** (configurável via `HC_INTERVAL`).
- Ciclo de leitura: **5s** (`CYCLE_INTERVAL_MS`). Janela deslizante de taxa: 12 leituras × 5s = 60s.
- `BOIA_MAX` (padrão 6 ciclos = ~30s) define quantos ciclos consecutivos de boia ausente + sensor em zona de perigo são necessários para declarar falha de boia durante monitoramento ativo.
- Toda falha técnica é notificada via Telegram, Blynk e ThingSpeak independentemente do caminho.
- Flags de falha (`boiaOkFlg`, `sensorOkFlg`) são RAM — resetam a cada boot (deep sleep).
