# Comportamento Operacional — ESP32 Flood Monitor

## Visão Geral

O sistema utiliza dois sensores complementares para detecção de alagamento:

- **Boia** — sensor de presença de água, responsável por acordar o ESP32 via interrupção de hardware (`ext0`) e sinalizar ATENÇÃO imediata.
- **Sensor Ultrassônico** — árbitro de nível, responsável por confirmar zonas de ATENÇÃO e RISCO durante o monitoramento contínuo.

O nível de alerta é determinado exclusivamente pelo sensor ultrassônico. A boia atua como gatilho e complemento.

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

## Caminhos Operacionais

### Caminho A — Health Check Saudável (mais comum)

**Condição de entrada:** Wake periódico (timer 60s), boia inativa, sensor em zona normal.

- Sistema acorda, lê boia e sensor
- Confirma funcionamento normal
- LED Verde fixo, LED Sistema 1 piscada lenta
- Notifica canais (Blynk, ThingSpeak) com status OK
- Retorna ao Deep Sleep

---

### Caminho B — Alagamento Confirmado (saudável)

**Condição de entrada:** Boia ativa (wake via `ext0`), sensor valida zona de ATENÇÃO (com tolerância de delay).

- Entra em modo ATENÇÃO automático
- LED Amarelo fixo, LED Sistema 1 piscada lenta
- Inicia monitoramento contínuo
- Durante o loop, o sensor ultrassônico pode escalar para RISCO:
  - LED Vermelho fixo substitui o Amarelo
  - LED Sistema mantém 1 piscada lenta (sem erro técnico)
- **Condição de saída:** boia desativa **e** sensor retorna à zona normal (com tolerância de delay entre os dois eventos)
- Ao encerrar: notifica canais, retorna ao Deep Sleep

---

### Caminho C — Falha de Boia (erro técnico)

**Condição de entrada:** Wake periódico, boia inativa, sensor detecta zona de ATENÇÃO ou RISCO.

- Sistema reporta falha técnica de boia (Telegram, Blynk, ThingSpeak)
- Entra em monitoramento contínuo mesmo sem confirmação da boia
- LED Amarelo fixo, LED Sistema 2 piscadas rápidas
- Durante o loop, o sensor pode escalar para RISCO:
  - LED Vermelho fixo substitui o Amarelo
  - LED Sistema mantém 2 piscadas rápidas (erro técnico persiste)
- **Condição de saída:** sensor retorna à zona normal — boia ignorada por ser suspeita
- Ao encerrar: notifica canais, retorna ao Deep Sleep

---

### Caminho D — Falha de Sensor (erro técnico, modo degradado)

**Condição de entrada:** Wake por boia ativa (`ext0`), sensor não corresponde (zona normal).

- Sistema reporta falha técnica de sensor (Telegram, Blynk, ThingSpeak)
- **Não entra em monitoramento contínuo**
- Reporta periodicamente status de ATENÇÃO pela boia, sem capacidade de confirmar RISCO
- LED Amarelo fixo, LED Sistema 3 piscadas rápidas
- Escalada para RISCO **impossibilitada** — sensor não é confiável

**Recuperação automática:** Se durante o modo degradado o sensor passar a reportar zona de ATENÇÃO ou RISCO de forma coerente com a boia ativa, o cenário de erro é encerrado e o sistema migra para o Caminho B ou B→RISCO respectivamente. O evento de recuperação é registrado como falha intermitente nos canais de notificação.

---

## Tabela Resumo

| Caminho | Boia | Sensor no wake | Status | LED Verde | LED Amarelo | LED Vermelho | LED Sistema |
|---------|------|----------------|--------|-----------|-------------|--------------|-------------|
| A | OFF | NORMAL | Normal | Fixo | OFF | OFF | 1 piscada lenta |
| B | ON | ATENÇÃO | Atenção | OFF | Fixo | OFF | 1 piscada lenta |
| B→RISCO | ON | RISCO (no loop) | Risco | OFF | OFF | Fixo | 1 piscada lenta |
| C | OFF | ATENÇÃO/RISCO | Erro boia | OFF | Fixo | OFF | 2 piscadas rápidas |
| C→RISCO | OFF | RISCO (no loop) | Erro boia + Risco | OFF | OFF | Fixo | 2 piscadas rápidas |
| D | ON | NORMAL | Erro sensor | OFF | Fixo | OFF | 3 piscadas rápidas |

---

## Notas

- O sensor ultrassônico é o único árbitro de **nível** — a boia não determina RISCO.
- A escalada de ATENÇÃO para RISCO acontece **dentro do loop contínuo**, não no momento do wake.
- O Health Check periódico ocorre a cada **60s** (configurável via `HC_INTERVAL`).
- Toda falha técnica é notificada via Telegram, Blynk e ThingSpeak independentemente do caminho.