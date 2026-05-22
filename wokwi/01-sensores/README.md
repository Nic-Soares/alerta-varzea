# 01-sensores

Objetivo: validar apenas a leitura dos sensores, sem estados, alertas, rede ou atuadores.

## O que testar

- Distancia ultrassonica bruta do JSN-SR04T, simulada com HC-SR04 no Wokwi.
- Estado da boia em `INPUT_PULLUP`, simulada com pushbutton como contato NA.
- Consistencia das leituras no Serial Monitor.

## Pinagem sugerida

- Trigger: GPIO 4
- Echo: GPIO 5
- Boia: GPIO 13

## Critério de aceitação

- A distancia aparece em centimetros no serial.
- O estado da boia alterna entre ativo e inativo.
- Nenhuma logica de alerta é executada aqui.
