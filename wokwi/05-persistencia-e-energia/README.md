# 05 - Persistencia e Energia (Wokwi)

Este teste valida o fluxo de NVS, debounce da boia, health check periodico e deep sleep.

O sketch:
- grava e recarrega contadores em `Preferences` (`bootCount` e `healthCount`);
- usa a boia como wake por IRQ/ext0 com debounce por software;
- roda um health check curto quando o timer acorda o ESP32;
- volta ao deep sleep depois do health check ou quando a boia desativa;
- imprime no Serial os eventos de wake e os valores persistidos.

## Como testar

1. Abra `diagram.json` no Wokwi.
2. Rode a simulação e observe `bootCount` e `wakeCause` no Serial.
3. Deixe a boia solta para ver o firmware entrar em deep sleep e acordar pelo timer.
4. Pressione a boia para forçar wake por IRQ e confirmar o debounce.
5. Ajuste a distância do HC-SR04 para validar o health check.

## Observações

- Os intervalos foram encurtados para a simulação ficar prática no Wokwi.
- `bootCount` e `healthCount` servem como prova visual de persistência entre wakes.
- O sensor ultrassônico é usado aqui como health check, não como lógica completa de estado.