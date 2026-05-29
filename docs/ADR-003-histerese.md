# ADR-003 — Histerese e confirmação dual nas transições de retorno

**Status:** Aceito (revisado)
**Data:** 2025
**Framework:** Arduino (ESP32)

---

## Contexto

A máquina de estados possui quatro estados: STANDBY, NORMAL, ATENCAO e RISCO.
As transições de escalada ocorrem quando a distância medida cai abaixo de um threshold:

```
dist < T_CRIT  ->  entra em RISCO
dist < T_WARN  ->  entra em ATENCAO
```

Sem histerese, as transições de retorno usariam os mesmos thresholds:

```
dist > T_CRIT  ->  volta para ATENCAO   (sem histerese)
dist > T_WARN  ->  volta para NORMAL    (sem histerese)
```

### Problema original: oscilação na fronteira

O sensor ultrassônico (HC-SR04 na maquete / JSN-SR04T no físico) pode oscilar
±0.5–1cm na fronteira do threshold, causando:
- Flickering entre estados (LED piscando sem sentido).
- Múltiplos alertas Telegram em sequência.
- Acionamento e desacionamento repetido da sirene — inaceitável.

### Problema secundário identificado em testes: boia desativa antes do sensor confirmar retorno

A boia física desativa em torno de ~16cm de distância do sensor (ponto de acionamento
físico da boia). O threshold de ATENÇÃO (`T_WARN`) é 17cm. Isso cria uma janela de
~1cm onde:

- A boia já desativou (água recuou abaixo de ~16cm)
- O sensor ainda lê entre 16–17cm (dentro da zona de ATENÇÃO)

Sem tratamento, a saída dessa zona exigiria o sensor atingir 17.5cm (T_WARN + HYST),
enquanto a boia já confirmou que a água recuou. Isso cria situação onde o sistema
permanece em ATENÇÃO mesmo com ambos os sensores indicando recessão.

Adicionalmente, se a boia desativa enquanto o sensor ainda indica ATENÇÃO e o nível
está claramente na zona de perigo (bem abaixo de T_WARN - HYST), isso é detectado
como falha de boia (transição B→C), não como saída normal.

---

## Decisão

Implementar **histerese assimétrica com confirmação dual** nas transições de retorno:

### RISCO → ATENCAO (apenas sensor)

```
Escalada:  dist < T_CRIT              ->  RISCO
Retorno:   dist > T_CRIT + HYST       ->  ATENCAO
```

### ATENCAO → NORMAL (sensor sozinho OU boia+sensor)

```
Escalada:   dist < T_WARN                              ->  ATENCAO

Retorno 1:  dist >= T_WARN + HYST                      ->  NORMAL  (sensor confirma sozinho)
Retorno 2:  !boiaAtiva && dist >= T_WARN - HYST        ->  NORMAL  (boia+sensor confirmam recessão)
```

O Retorno 2 captura o cenário físico de recessão gradual: a boia desativa quando a
água recua abaixo de seu ponto de acionamento (~16cm) e o sensor confirma que o nível
está na zona de fronteira (entre T_WARN - HYST e T_WARN). Ambos os sensores concordam
que a água está recuando — a transição é aceita sem exigir que o sensor alcance T_WARN + HYST.

**Invariante de segurança:** O Retorno 2 só se aplica quando `boiaOkFlg = true` (boia
considerada confiável). No Caminho C (boia suspeita), `boiaAtiva = true` é passado
artificialmente para a StateMachine, neutralizando o Retorno 2. Apenas o Retorno 1 se aplica.

### Valores calibrados (maquete HC-SR04, distMax=25cm)

| Parâmetro | Valor | Observação |
|-----------|:-----:|------------|
| `T_WARN` | 17.0 cm | 1cm acima do ponto de acionamento da boia (~16cm) |
| `T_CRIT` | 11.0 cm | ~14cm de água na maquete |
| `HYST` | 0.5 cm | Saída boia+sensor ≥ 16.5cm; sensor sozinho ≥ 17.5cm |

---

## Implementação

```cpp
// StateMachine::update(float dist_cm, bool boiaAtiva)
case ATENCAO:
    if (dist_cm < _tCrit) {
        next = RISCO;
    } else if (dist_cm >= _tWarn + _hyst) {
        next = NORMAL;  // sensor sozinho confirma retorno
    } else if (!boiaAtiva && dist_cm >= _tWarn - _hyst) {
        next = NORMAL;  // boia + sensor confirmam água recuando na zona de transição
    }
    break;
```

O parâmetro `boiaAtiva` é `true` quando `boiaOkFlg = false` (Caminho C), efetivamente
desabilitando o Retorno 2 e fazendo o sensor operar como árbitro exclusivo.

---

## Consequências

**Positivas:**
- Elimina flickering causado por oscilação na fronteira.
- Evita múltiplos alertas Telegram desnecessários.
- Sirene não liga e desliga repetidamente.
- Saída natural de ATENÇÃO quando boia e sensor concordam em recessão, sem esperar
  o sensor alcançar T_WARN + HYST.
- HYST configurável via `Preferences` sem reflash.

**Negativas / trade-offs:**
- Zona de transição dupla (16.5cm a 17.5cm) pode parecer complexa; documentada aqui.
- O Retorno 2 depende da confiabilidade da boia — se a boia for suspeita (Caminho C),
  o sistema é mais conservador e exige o Retorno 1.

**Invariante de segurança:**
A histerese se aplica **somente** nas transições de retorno (desescalada).
Transições de escalada são imediatas ao cruzar o threshold, sem margem.
