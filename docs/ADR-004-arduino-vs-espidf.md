# ADR-004 — Arduino framework em vez de ESP-IDF

**Status:** Aceito
**Data:** 2025

---

## Contexto

O PlatformIO suporta dois frameworks para o ESP32:

**ESP-IDF (Espressif IoT Development Framework)**
- Framework nativo da Espressif para o ESP32.
- APIs de baixo nivel: `esp_wifi.h`, `nvs.h`, `esp_http_client.h`, `driver/gpio.h`.
- Ponto de entrada: `extern "C" void app_main()`.
- Controle fino de tasks FreeRTOS, interrupcoes, memoria.
- Documentacao extensa porem verbosa; curva de aprendizado alta.

**Arduino framework**
- Camada de abstracao sobre o ESP-IDF.
- APIs familiares: `WiFi.h`, `Preferences.h`, `HTTPClient.h`, `setup()`/`loop()`.
- Ecossistema de bibliotecas maduro: Blynk, ThingSpeak, sensores.
- Codigo validado previamente no Wokwi com Arduino.
- Mesma capacidade tecnica para esse projeto com menor fricao de desenvolvimento.

O projeto teve seu codigo inicial desenvolvido e validado no Wokwi usando Arduino.
O `platformio.ini` gerado automaticamente pelo PlatformIO veio com `framework = espidf`,
o que criaria reescrita completa de todo o codigo ja validado.

---

## Decisao

Adotar **Arduino framework** (`framework = arduino` no `platformio.ini`).

```ini
[env:esp32doit-devkit-v1]
platform      = espressif32
board         = esp32doit-devkit-v1
framework     = arduino
monitor_speed = 115200
```

O Arduino no ESP32 via PlatformIO ainda permite o uso direto de headers ESP-IDF quando
necessario (ex: `esp_sleep.h` para deep sleep, `esp_task_wdt.h` para WDT), oferecendo
o melhor dos dois mundos sem a penalidade de reescrever toda a camada de conectividade.

---

## Consequencias

**Positivas:**
- Zero reescrita: todo o codigo validado no Wokwi funciona diretamente.
- `Preferences.h` substitui `nvs.h` com API muito mais simples.
- `WiFi.h` + `HTTPClient.h` substituem `esp_wifi.h` + `esp_http_client.h`.
- Bibliotecas de terceiros (Blynk, etc.) distribuidas como Arduino libs funcionam.
- `setup()`/`loop()` simplificam a estrutura frente ao `app_main()` com FreeRTOS manual.
- Testes unitarios nativos (env:native) funcionam para logica pura sem mudancas.

**Negativas / trade-offs:**
- Overhead da camada Arduino sobre o ESP-IDF (geralmente negligenciavel para este projeto).
- Menos controle sobre tasks FreeRTOS — aceitavel porque nao ha requisito de multi-task
  complexo nesse projeto.
- Algumas APIs ESP-IDF nao tem wrapper Arduino equivalente (ex: `esp_sleep`,
  `esp_task_wdt`) e sao usadas diretamente via include do ESP-IDF mesmo no Arduino.

**Revisao futura:**
Se o projeto evoluir para multiplos pontos de monitoramento com comunicacao entre
dispositivos via MQTT ou BLE, avaliar migracao para ESP-IDF para maior controle de tasks.
