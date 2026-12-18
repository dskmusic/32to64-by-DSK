// Plugin VST2 de prueba (un seno al recibir nota): sirve para comprobar el alojamiento VST2 de 32 y 64 bits.
#include "../Source/Vst2Abi.h"
#include <cmath>
#include <cstring>

using namespace s2t::vst2;

namespace
{
struct State { double sr = 44100.0, phase = 0.0, freq = 0.0, gain = 0.0; float param = 0.25f; int prog = 0; };
const char* kProgNames[3] = { "Sine", "Octave", "Quiet" }; // preset 1 = una octava arriba, preset 2 = muy suave
State gState;

intptr_t S2T_VSTCALL dispatch (AEffect*, int32_t op, int32_t idx, intptr_t value, void* ptr, float opt)
{
    switch (op)
    {
        case effSetSampleRate: gState.sr = opt; return 0;
        case effGetEffectName: std::memcpy (ptr, "S2T Test Synth", 15); return 1;
        case effGetParamName:  std::memcpy (ptr, "Level", 6); return 0;
        case effSetProgram:    gState.prog = (int) value; return 0;
        case effGetProgram:    return gState.prog;
        case effGetProgramNameIndexed: if (idx < 0 || idx > 2) return 0; std::strcpy ((char*) ptr, kProgNames[idx]); return 1;
        case effProcessEvents:
        {
            auto* ev = (Events*) ptr;
            for (int i = 0; i < ev->numEvents; ++i)
            {
                auto* m = (MidiEvent*) ev->events[i];
                if (m->type != 1) continue;
                const int st = m->midiData[0] & 0xf0, note = m->midiData[1], vel = m->midiData[2];
                if (st == 0x90 && vel > 0) { gState.freq = 440.0 * std::pow (2.0, (note - 69) / 12.0) * (gState.prog == 1 ? 2.0 : 1.0); gState.gain = vel / 127.0 * 0.5 * (gState.prog == 2 ? 0.1 : 1.0); }
                else if (st == 0x80 || st == 0x90) gState.gain = 0.0;
            }
            return 1;
        }
        default: (void) value; return 0;
    }
}
void S2T_VSTCALL processReplacing (AEffect*, float**, float** out, int32_t n)
{
    for (int i = 0; i < n; ++i)
    {
        const float s = (float) (std::sin (gState.phase) * gState.gain);
        gState.phase += 6.283185307179586 * gState.freq / gState.sr;
        out[0][i] = s; out[1][i] = s;
        out[2][i] = s * 0.5f; out[3][i] = s * 0.5f; // salida 2: la misma señal a media amplitud (para probar varias salidas)
    }
}
void S2T_VSTCALL setParameter (AEffect*, int32_t, float v) { gState.param = v; }
float S2T_VSTCALL getParameter (AEffect*, int32_t) { return gState.param; }
AEffect gEffect;
}

extern "C" __declspec (dllexport) AEffect* S2T_VSTCALL VSTPluginMain (HostCallback)
{
    std::memset (&gEffect, 0, sizeof gEffect);
    gEffect.magic = kMagic;
    gEffect.dispatcher = dispatch;
    gEffect.setParameter = setParameter;
    gEffect.getParameter = getParameter;
    gEffect.processReplacing = processReplacing;
    gEffect.numPrograms = 3; gEffect.numParams = 1; gEffect.numInputs = 0; gEffect.numOutputs = 4;
    gEffect.flags = (1 << 4) | flagIsSynth;
    gEffect.uniqueID = 0x53325431;
    return &gEffect;
}
