#pragma once
#include "config/Config.h"

struct PendingAlert {
    char          text[200];
    unsigned long ts_ms;
};

class AlertQueue {
public:
    void   push(const char* text, unsigned long ts_ms);
    bool   pop(PendingAlert& out);
    bool   empty() const  { return _count == 0; }
    size_t count() const  { return _count; }

private:
    PendingAlert _items[ALERT_QUEUE_MAX]{};
    size_t _head  = 0;
    size_t _tail  = 0;
    size_t _count = 0;
};
