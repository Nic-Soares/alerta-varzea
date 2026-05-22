# ADR-001 — Wake por GPIO IRQ em vez de polling no sensor boia

**Status:** Aceito
**Data:** 2025
**Framework:** Arduino (ESP32)

---

## Contexto

O sensor boia e o gatilho para iniciar o monitoramento ativo. Havia duas abordagens
para detectar sua ativacao a partir do deep sleep:

**Opcao A — Polling por timer:** o ESP32 acorda periodicamente, le o estado do pino
via `digitalRead()`, e volta a dormir se nada mudou.

**Opcao B — Wake por interrupcao (IRQ):** o ESP32 configura o pino da boia como
fonte de wake via `esp_sleep_enable_ext0_wakeup` e permanece em deep sleep ate que
a borda de descida do sinal ocorra, acordando imediatamente. No Arduino, o IRQ e
registrado via `attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), isr, CHANGE)`.

O sistema opera em cenario de emergencia: enchentes podem se desenvolver em minutos.
Um intervalo de polling longo atrasa o inicio do monitoramento de forma critica; um
intervalo curto aumenta consumo de energia desnecessariamente durante longos periodos
sem chuva.

---

## Decisao

Adotar **wake por GPIO IRQ** (`esp_sleep_enable_ext0_wakeup`) no pino do sensor boia.

A ISR no Arduino e declarada com `IRAM_ATTR` para garantir que seja carregada na RAM
interna e executada corretamente durante interrupcoes:

```cpp
void IRAM_ATTR onBoiaISR() {
    boiaTick = millis();
    boiaFlag = true;
}
// no setup():
attachInterrupt(digitalPinToInterrupt(GPIO_BOIA), onBoiaISR, CHANGE);
```

O polling por timer e mantido **apenas** para o health check periodico, com intervalo
configuravel via `Preferences` (chave `HC_INTERVAL`, padrao 300s).

---

## Consequencias

**Positivas:**
- Latencia de resposta proxima de zero: ESP32 acorda em ~1-5ms apos a boia ser ativada.
- Consumo reduzido: chip permanece em deep sleep (~10uA) sem acordar para polling da boia.
- Codigo mais simples: sem gerenciamento de estado entre ciclos de sleep para a boia.

**Negativas / trade-offs:**
- Requer debounce por software apos o wake (200ms, configuravel via `DEBOUNCE_MS`),
  pois sensores de boia oscilam na superficie da agua.
- `ext0` suporta apenas um pino RTC GPIO como fonte de wake. Se um segundo sensor
  precisar acionar wake no futuro, migrar para `ext1` (multiplos pinos).
- Se o sinal da boia for mantido LOW continuamente (boia presa), o sistema nao retorna
  ao deep sleep pelo caminho normal — implementar timeout de sessao.

**Neutras:**
- O sinal da bomba d'agua continua sendo lido como contexto operacional apos o wake,
  mas nao e fonte de wake nem gate do sistema.
