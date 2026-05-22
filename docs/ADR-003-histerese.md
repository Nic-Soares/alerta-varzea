# ADR-003 — Histerese nas transicoes de retorno entre estados

**Status:** Aceito
**Data:** 2025
**Framework:** Arduino (ESP32)

---

## Contexto

A maquina de estados possui quatro estados: STANDBY, NORMAL, ATENCAO e RISCO.
As transicoes de escalada ocorrem quando a distancia medida cai abaixo de um threshold:

```
dist < T_CRIT  ->  entra em RISCO
dist < T_WARN  ->  entra em ATENCAO
```

Sem histerese, as transicoes de retorno usariam os mesmos thresholds:

```
dist > T_CRIT  ->  volta para ATENCAO   (sem histerese)
dist > T_WARN  ->  volta para NORMAL    (sem histerese)
```

O problema: o JSN-SR04T tem resolucao de ~1-3mm e a boia oscila com o movimento
da agua. Quando o nivel esta proximo de T_WARN ou T_CRIT, leituras consecutivas
podem alternar entre `dist < threshold` e `dist > threshold` varias vezes por segundo,
causando:
- Flickering entre estados (LED piscando sem sentido).
- Multiplos alertas Telegram em sequencia ultrapassando o cooldown.
- Acionamento e desacionamento repetido da sirene — inaceitavel.

---

## Decisao

Implementar **histerese simetrica** nas transicoes de retorno. O retorno a um estado
inferior exige que a distancia supere o threshold mais uma margem H (configuravel via
`Preferences`, chave `HYST`, padrao 3cm):

```
Escalada:  dist < T_CRIT             ->  RISCO
Retorno:   dist > T_CRIT + H         ->  ATENCAO

Escalada:  dist < T_WARN             ->  ATENCAO
Retorno:   dist > T_WARN + H         ->  NORMAL
```

Exemplo com T_WARN=50cm, T_CRIT=30cm, H=3cm:

| Evento | Distancia | Transicao |
|--------|:---------:|-----------|
| Nivel sobe | 49 cm | NORMAL -> ATENCAO |
| Nivel oscila | 51 cm | permanece ATENCAO (< 53 = T_WARN + H) |
| Nivel cai | 54 cm | ATENCAO -> NORMAL |

Implementado na classe `StateMachine::update()` como switch sobre o estado atual,
sem dependencia de hardware ou framework.

---

## Consequencias

**Positivas:**
- Elimina flickering causado por oscilacao natural da boia.
- Evita multiplos alertas Telegram desnecessarios na fronteira do threshold.
- Sirene nao liga e desliga repetidamente.
- H ajustavel via `Preferences` sem reflash; pode ser afinado em campo apos calibracao.

**Negativas / trade-offs:**
- Cria zona morta de H cm ao redor de cada threshold de retorno. H muito grande
  atrasa a desescalada mesmo com nivel real caido.
- Valor padrao de 3cm e conservador para o JSN-SR04T em agua. Ajustar se as
  oscilacoes observadas na calibracao forem maiores
  (ver coluna `oscilacao_boia_cm` no CSV de calibracao).

**Invariante de seguranca:**
A histerese se aplica **somente** nas transicoes de retorno (desescalada).
Transicoes de escalada sao imediatas ao cruzar o threshold, sem margem.
Seguranca em caso de enchente exige resposta rapida na subida.
