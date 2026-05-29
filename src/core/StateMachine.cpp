#include "core/StateMachine.h"
#include <math.h>

void StateMachine::configure(float tWarn, float tCrit, float hyst) {
    _tWarn = tWarn;
    _tCrit = tCrit;
    _hyst  = hyst;
}

SystemState StateMachine::update(float dist_cm, bool boiaAtiva) {
    SystemState next = _state;

    switch (_state) {
        case STANDBY:
        case NORMAL:
            if      (dist_cm < _tCrit) next = RISCO;
            else if (dist_cm < _tWarn) next = ATENCAO;
            else                       next = NORMAL;
            break;

        case ATENCAO:
            if (dist_cm < _tCrit) {
                next = RISCO;
            } else if (dist_cm >= _tWarn + _hyst) {
                next = NORMAL;  // sensor sozinho confirma retorno
            } else if (!boiaAtiva && dist_cm >= _tWarn - _hyst) {
                next = NORMAL;  // boia + sensor confirmam agua recuando na zona de transicao
            }
            break;

        case RISCO:
            if (dist_cm > _tCrit + _hyst) next = ATENCAO;
            break;
    }

    if (next != _state) resetEventFlags();
    _state = next;
    return _state;
}

void StateMachine::addLeitura(float dist_cm, unsigned long ts_ms) {
    _janela[_jIdx] = { dist_cm, ts_ms };
    _jIdx = (_jIdx + 1) % JANELA_LEITURAS;
    if (_jCount < JANELA_LEITURAS) _jCount++;
}

float StateMachine::calcularTaxa() const {
    if (_jCount < 2) return 0.0f;
    uint8_t antiga  = (_jIdx - _jCount + JANELA_LEITURAS) % JANELA_LEITURAS;
    uint8_t recente = (_jIdx - 1 + JANELA_LEITURAS)       % JANELA_LEITURAS;
    float deltaDist = _janela[antiga].dist - _janela[recente].dist;
    float deltaMin  = (_janela[recente].ts_ms - _janela[antiga].ts_ms) / 60000.0f;
    if (deltaMin < 0.001f) return 0.0f;
    return deltaDist / deltaMin;  // positivo = subindo, negativo = baixando
}

float StateMachine::projetarMinutos(float distAtual, float threshold, float taxa) const {
    if (taxa <= 0.0f) return -1.0f;
    return (distAtual - threshold) / taxa;
}

bool StateMachine::verificarEstabilizacao(float taxa) {
    if (fabsf(taxa) < TAXA_ESTAVEL) {
        _ciclosEstaveis++;
    } else {
        _ciclosEstaveis = 0;
    }
    return _ciclosEstaveis >= LEITURAS_ESTAVEL;
}

void StateMachine::resetEventFlags() {
    estabilizacaoReportada  = false;
    nivelBaixandoReportado  = false;
    taxaAnterior            = 0.0f;
    _ciclosEstaveis         = 0;
}
