#pragma once
#include <Arduino.h>

class TelegramClient {
public:
    void configure(const char* token, const char* chatId);
    bool hasCredentials() const;
    bool sendMessage(const String& text);

private:
    char _token[128]  = "";
    char _chatId[32]  = "";
};
