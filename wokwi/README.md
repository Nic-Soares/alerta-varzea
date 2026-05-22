# Wokwi — partes do projeto

Esta pasta organiza o projeto em fatias pequenas para validação incremental no Wokwi.

## Ordem sugerida de testes

1. `01-sensores` - leitura do sensor ultrassonico e boia, sem alertas.
2. `02-maquina-estados` - transicoes NORMAL, ATENCAO e RISCO com thresholds fixos.
3. `03-atuadores-locais` - LEDs e sirene, sem rede.
4. `04-conectividade` - WiFi, Telegram, Blynk e ThingSpeak isolados.
5. `05-persistencia-e-energia` - NVS, debounce, health check e deep sleep.
6. `06-integracao-final` - junção das partes já validadas.

## Como usar

Cada subdiretorio pode conter um sketch de simulacao, notas da parte e entradas de teste.
Assim fica possivel validar um comportamento por vez antes de integrar tudo no firmware principal.
