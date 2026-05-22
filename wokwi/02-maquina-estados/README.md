# 02 - Máquina de Estados (Wokwi)

Este exemplo valida as transições da máquina de estados com thresholds fixos,
mas com uma regra importante: a boia tem prioridade para indicar o inicio de
ATENCAO.

Estados:
- NORMAL: distancia alta e boia inativa.
- ATENCAO: boia ativa; o sensor apenas confirma esse estado quando o sistema ja foi acordado.
- RISCO: distancia muito proxima ou condicao critica sustentada.

Como usar:
- Abra o `diagram.json` no Wokwi para simular o ESP32 com o sensor HC-SR04 e a boia (pushbutton).
- Observe o console serial para ver transições e o estado atual.

Regra de operacao documentada:
- A boia dispara primeiro a transicao para ATENCAO e tambem atua como sinal de
	wake-up do sistema quando o sensor ultrassonico esta em sleep.
- O sensor ultrassonico pode confirmar ATENCAO quando acordado, mas em operacao
	normal ele fica em sleep na maior parte do tempo para economizar energia.
- Se o sensor indicar a faixa de ATENCAO enquanto a boia nao estiver ativa, isso
	deve ser tratado como possivel problema tecnico na boia, no acionamento ou na
	configuracao da boia, porque a boia e quem tem prioridade para iniciar
	ATENCAO.

Thresholds fixos no sketch:
- RISCO: distancia < 30 cm
- ATENCAO: boia ativa e distancia >= 30 cm
- NORMAL: distancia >= 80 cm e boia inativa
