#pragma once
#include "config/Config.h"

class StateMachine {
public:
    void        configure(float tWarn, float tCrit, float hyst);
    SystemState update(float dist_cm, bool boiaAtiva = true);
    SystemState getState() const { return _state; }
    uint8_t     getJCount() const { return _jCount; }

    void  addLeitura(float dist_cm, unsigned long ts_ms);
    float calcularTaxa() const;
    float projetarMinutos(float distAtual, float threshold, float taxa) const;
    bool  verificarEstabilizacao(float taxa);
    void  resetEventFlags();

    bool  estabilizacaoReportada = false;
    bool  nivelBaixandoReportado = false;
    float taxaAnterior           = 0.0f;

private:
    struct SlideEntry { float dist; unsigned long ts_ms; };

    SystemState _state  = STANDBY;
    float       _tWarn  = DEFAULT_T_WARN;
    float       _tCrit  = DEFAULT_T_CRIT;
    float       _hyst   = DEFAULT_HYST;

    SlideEntry _janela[JANELA_LEITURAS]{};
    uint8_t    _jIdx           = 0;
    uint8_t    _jCount         = 0;
    int        _ciclosEstaveis = 0;
};
