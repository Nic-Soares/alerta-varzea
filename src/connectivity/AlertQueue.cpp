#include "connectivity/AlertQueue.h"
#include <string.h>

void AlertQueue::push(const char* text, unsigned long ts_ms) {
    if (_count == ALERT_QUEUE_MAX) {
        _head = (_head + 1) % ALERT_QUEUE_MAX;
        _count--;
    }
    strncpy(_items[_tail].text, text, sizeof(_items[_tail].text) - 1);
    _items[_tail].text[sizeof(_items[_tail].text) - 1] = '\0';
    _items[_tail].ts_ms = ts_ms;
    _tail = (_tail + 1) % ALERT_QUEUE_MAX;
    _count++;
}

bool AlertQueue::pop(PendingAlert& out) {
    if (_count == 0) return false;
    out = _items[_head];
    _head = (_head + 1) % ALERT_QUEUE_MAX;
    _count--;
    return true;
}
