# 06 - Integracao Final (Wokwi)

Esta fatia junta o que foi validado nas partes anteriores:
- sensores e boia;
- maquina de estados com `NORMAL`, `ATENCAO` e `RISCO`;
- LEDs e sirene local;
- WiFi, Telegram, Blynk e ThingSpeak;
- persistencia com `Preferences`;
- debounce da boia;
- health check periodico.

## O que este sketch faz

- usa o HC-SR04 para classificar o nivel da agua;
- trata a boia como gatilho principal para iniciar o monitoramento;
- aplica histerese nas transicoes de retorno;
- atualiza LEDs, rele/sirene e Serial conforme o estado;
- envia notificacoes pela rede quando ha credenciais configuradas;
- salva contadores e parametros em NVS;
- simula o standby/deep sleep de forma estavel no Wokwi.

## Como usar

1. Abra `diagram.json` no Wokwi.
2. Rode a simulacao e observe o Serial Monitor.
3. Use a boia para iniciar e encerrar o monitoramento.
4. Mova o HC-SR04 para provocar `NORMAL`, `ATENCAO` e `RISCO`.
5. Se quiser testar rede real, preencha os tokens no topo de `src/main.cpp`.

## Observacao importante

No Wokwi, esta versao usa standby simulado para evitar o ciclo de reset que pode acontecer com deep sleep real na simulacao. A logica de estados, alertas e persistencia continua alinhada com o firmware final.