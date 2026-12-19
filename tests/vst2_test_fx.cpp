// Efecto VST2 de prueba: L = 0.5*L, R = -0.5*R (polaridad invertida), latencia 64. Sirve para comprobar la entrada de audio (32 y 64 bits).
#include "../Source/Vst2Abi.h"
#include <cstring>

using namespace s2t::vst2;

namespace
{
intptr_t S2T_VSTCALL dispatch (AEffect*, int32_t op, int32_t, intptr_t, void* ptr, float)
{
    if (op == effGetEffectName) { std::memcpy (ptr, "S2T Test FX", 12); return 1; }
    return 0;
}
void S2T_VSTCALL processReplacing (AEffect*, float** in, float** out, int32_t n)
{
    for (int i = 0; i < n; ++i) { out[0][i] = 0.5f * in[0][i]; out[1][i] = -0.5f * in[1][i]; }
}
void S2T_VSTCALL setParameter (AEffect*, int32_t, float) {}
float S2T_VSTCALL getParameter (AEffect*, int32_t) { return 0.0f; }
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
    gEffect.numPrograms = 1; gEffect.numParams = 1; gEffect.numInputs = 2; gEffect.numOutputs = 2;
    gEffect.initialDelay = 64;
    gEffect.flags = (1 << 4); // processReplacing, sin flagIsSynth
    gEffect.uniqueID = 0x53325446;
    return &gEffect;
}
