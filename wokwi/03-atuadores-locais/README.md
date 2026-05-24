# 03 - Atuadores Locais (Wokwi)

Valida os LEDs e a sirene (rele) localmente, sem conectividade de rede.

Comportamento:
- `NORMAL`: LED verde ligado.
- `ATENCAO`: LED amarelo ligado.
- `RISCO`: LED vermelho ligado + sirene ativada.
- LED azul mostra que o sistema está ativo (pisca rápido enquanto monitorando).

Como usar:
- Abra `diagram.json` no Wokwi e rode a simulação.
- Use a boia (pushbutton) para forçar `ATENCAO` e mova o HC-SR04 para simular distância.
- Observe o console serial e os LEDs/sirene na simulação.

Regras principais:
- A boia continua sendo o gatilho principal para sair de `NORMAL` e entrar em
  `ATENCAO`.
- O sensor ultrassonico e complementar: se a distancia entrar na faixa de
  `ATENCAO`, o sistema tambem entra em `ATENCAO` mesmo sem boia ativa.
- Quando o sensor acusa `ATENCAO` sem a boia, a boia passa a ser considerada
  possivelmente falha, porque ela e o sensor complementar deveriam concordar
  quando ambos estao operacionais.
