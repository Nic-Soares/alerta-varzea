# 04 - Conectividade (Wokwi)

Este teste valida WiFi, Telegram, Blynk e ThingSpeak de forma isolada, sem sensores
nem atuadores.

O sketch:
- conecta ao WiFi usando `Wokwi-GUEST` por padrao;
- faz um envio de teste para o Telegram Bot API;
- faz uma atualizacao de teste no Blynk;
- faz uma escrita de teste no ThingSpeak;
- imprime no Serial o codigo HTTP de cada chamada.

## Onde colocar as credenciais

Abra `src/main.cpp` e edite o bloco de configuracao no topo do arquivo:

- `WIFI_SSID`
- `WIFI_PASS`
- `TG_TOKEN`
- `TG_CHAT_ID`
- `BLYNK_TEMPLATE_ID`
- `BLYNK_TEMPLATE_NAME`
- `BLYNK_TOKEN`
- `TS_API_KEY`
- `TS_CHANNEL`

## Como usar

1. Abra `diagram.json` no Wokwi.
2. Ajuste os tokens no arquivo `src/main.cpp` se quiser testar com credenciais reais.
3. Rode a simulacao e observe o Serial Monitor.

## Regras do teste

- WiFi tem 3 tentativas de conexao, alinhado ao fluxo documentado no projeto.
- Telegram usa `POST` com JSON.
- Blynk e ThingSpeak usam `HTTP GET`.
- Se uma credencial estiver vazia, o envio correspondente e pulado com aviso no Serial.
