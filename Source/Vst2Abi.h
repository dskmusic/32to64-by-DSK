#pragma once
// Interfaz binaria VST2 mínima (definida a mano, sin SDK de Steinberg). Ver Vst2Host.h.
#include <cstdint>

namespace s2t::vst2
{
#if defined(_WIN32) && ! defined(_WIN64)
 #define S2T_VSTCALL __cdecl
#else
 #define S2T_VSTCALL
#endif

#pragma pack(push, 8)
struct AEffect;
using HostCallback = intptr_t (S2T_VSTCALL*) (AEffect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
using Dispatcher   = intptr_t (S2T_VSTCALL*) (AEffect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
using ProcessFn    = void (S2T_VSTCALL*) (AEffect*, float** in, float** out, int32_t frames);
using SetParamFn   = void (S2T_VSTCALL*) (AEffect*, int32_t index, float value);
using GetParamFn   = float (S2T_VSTCALL*) (AEffect*, int32_t index);

struct AEffect
{
    int32_t magic;                 // 'VstP'
    Dispatcher dispatcher;
    ProcessFn process;             // obsoleto
    SetParamFn setParameter;
    GetParamFn getParameter;
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID, version;
    ProcessFn processReplacing;
    ProcessFn processDoubleReplacing; // (firma distinta, no se usa)
    char future[56];
};

struct ERect { int16_t top, left, bottom, right; };

struct MidiEvent
{
    int32_t type;          // 1 = MIDI
    int32_t byteSize;      // sizeof (MidiEvent)
    int32_t deltaFrames;
    int32_t flags;
    int32_t noteLength, noteOffset;
    char midiData[4];
    char detune, noteOffVelocity, reserved1, reserved2;
};

struct Events
{
    int32_t numEvents;
    intptr_t reserved;
    void* events[1]; // en realidad numEvents punteros (se reserva más memoria)
};

struct TimeInfo
{
    double samplePos, sampleRate, nanoSeconds, ppqPos, tempo, barStartPos, cycleStartPos, cycleEndPos;
    int32_t timeSigNumerator, timeSigDenominator, smpteOffset, smpteFrameRate, samplesToNextClock, flags;
};
#pragma pack(pop)

constexpr int32_t kMagic = 0x56737450; // 'VstP'
// opcodes del plugin
enum : int32_t { effOpen = 0, effClose = 1, effSetProgram = 2, effGetProgram = 3, effGetProgramName = 5, effGetParamLabel = 6, effGetParamDisplay = 7, effGetParamName = 8,
                 effSetSampleRate = 10, effSetBlockSize = 11, effMainsChanged = 12, effEditGetRect = 13, effEditOpen = 14,
                 effEditClose = 15, effEditIdle = 19, effGetChunk = 23, effSetChunk = 24, effProcessEvents = 25,
                 effGetProgramNameIndexed = 29, effGetEffectName = 45, effGetVendorString = 47, effGetProductString = 48, effBeginSetProgram = 67, effEndSetProgram = 68, effStartProcess = 71, effStopProcess = 72 };
// opcodes del host
enum : int32_t { amAutomate = 0, amVersion = 1, amCurrentId = 2, amIdle = 3, amWantMidi = 6, amGetTime = 7, amIOChanged = 13,
                 amSizeWindow = 15, amGetSampleRate = 16, amGetBlockSize = 17, amGetVendorString = 32, amGetProductString = 33,
                 amGetVendorVersion = 34, amCanDo = 37, amGetLanguage = 38, amUpdateDisplay = 42 };
enum : int32_t { flagHasEditor = 1, flagProgramChunks = 1 << 5, flagIsSynth = 1 << 8 };
enum : int32_t { timePlaying = 1 << 1, timePpqValid = 1 << 9, timeTempoValid = 1 << 10, timeSigValid = 1 << 13 };

}
