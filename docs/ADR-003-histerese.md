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

### Arquitetura fisica do sistema de medicao

O sensor ultrass onico (HC-SR04 na maquete / JSN-SR04T no fisico) fica fixo no
topo de uma **tubulacao transparente vertical**, apontando para baixo. Dentro dessa
tubulacao ha uma **boia de suporte dedicada** que flutua na superficie da agua e
serve de alvo para o sensor. A tubulacao confina a boia de suporte, impedindo
deslocamento lateral e garantindo que o alvo esteja sempre alinhado com o sensor.

A **boia de nivel** e um sensor separado (GPIO 13) que aciona o IRQ de wake quando
a agua atinge sua posicao — nao tem relacao com a medicao ultrass onica.

Essa arquitetura confinada reduz significativamente a oscilacao do alvo comparado
a medicao direta em agua aberta. Ainda assim, vibracao da agua dentro do tubo e
resolucao do sensor (~1-3mm) podem causar leituras alternando entre
`dist < threshold` e `dist > threshold` na fronteira, causando:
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

Exemplo com T_WARN=19cm, T_CRIT=7cm, H=3cm:

| Evento | Distancia | Transicao |
|--------|:---------:|-----------|
| Nivel sobe | 18 cm | NORMAL -> ATENCAO |
| Nivel oscila | 20 cm | permanece ATENCAO (< 22 = T_WARN + H) |
| Nivel cai | 23 cm | ATENCAO -> NORMAL |

Implementado na classe `StateMachine::update()` como switch sobre o estado atual,
sem dependencia de hardware ou framework.

---

## Consequencias

**Positivas:**
- Elimina flickering causado por vibracao da agua dentro da tubulacao.
- Evita multiplos alertas Telegram desnecessarios na fronteira do threshold.
- Sirene nao liga e desliga repetidamente.
- H ajustavel via `Preferences` sem reflash; pode ser afinado em campo apos calibracao.

**Negativas / trade-offs:**
- Cria zona morta de H cm ao redor de cada threshold de retorno. H muito grande
  atrasa a desescalada mesmo com nivel real caido.
- Como a boia de suporte fica confinada na tubulacao, a oscilacao e menor do que
  em agua aberta. O valor padrao de 3cm pode ser conservador — reduzir para 1-2cm
  se os testes mostrarem oscilacao pequena.
  (ver coluna `oscilacao_boia_cm` no CSV de calibracao).

**Invariante de seguranca:**
A histerese se aplica **somente** nas transicoes de retorno (desescalada).
Transicoes de escalada sao imediatas ao cruzar o threshold, sem margem.
Seguranca em caso de enchente exige resposta rapida na subida.