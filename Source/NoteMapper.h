#pragma once
// Transposición, rango de teclas y curva de velocidad para las notas que van al plugin.
// Sin dependencias (ni JUCE) para poder probarlo en host_test. Se usa SOLO en el hilo de audio.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace s2t
{
struct NoteMap
{
    int transpose = 0, lo = 0, hi = 127;
    int curve = 0; // 0 lineal, 1 suave, 2 dura, 3 fija (100)
    bool active() const noexcept { return transpose != 0 || lo > 0 || hi < 127 || curve != 0; }
};

class NoteMapper
{
public:
    NoteMapper() { reset(); }
    void reset() noexcept { for (auto& c : sent) for (auto& n : c) n = kNone; recorded = 0; }
    bool pending() const noexcept { return recorded > 0; } // hay notas pulsadas con mapeo distinto del original

    static int curveVel (int v, int curve) noexcept
    {
        const double x = std::clamp (v, 1, 127) / 127.0;
        double y = x;
        if (curve == 1) y = std::pow (x, 0.7);        // suave: sube más fácil
        else if (curve == 2) y = std::pow (x, 1.5);   // dura: hay que pulsar más fuerte
        else if (curve == 3) return 100;
        return std::clamp ((int) std::lround (y * 127.0), 1, 127); // nunca 0: la velocidad 0 sería un note-off
    }

    // Note-on. Devuelve la nota a enviar (o -1 = descartar) y deja en 'vel' la velocidad resultante.
    int on (int ch, int note, int& vel, const NoteMap& m) noexcept
    {
        ch &= 15; note &= 127;
        int out = note + m.transpose;
        if (note < m.lo || note > m.hi || out < 0 || out > 127) out = -1;
        if (out >= 0) vel = curveVel (vel, m.curve);
        store (ch, note, out < 0 ? kDropped : (out == note ? kNone : (int8_t) out));
        return out;
    }

    // Note-off: va a la nota que realmente se envió en el note-on (aunque los ajustes hayan cambiado entre medias). -1 = descartar.
    int off (int ch, int note) noexcept
    {
        ch &= 15; note &= 127;
        const int s = sent[ch][note];
        store (ch, note, kNone);
        return s == kNone ? note : (s == kDropped ? -1 : s);
    }

private:
    static constexpr int8_t kNone = -2, kDropped = -1;
    int8_t sent[16][128];
    int recorded = 0;
    void store (int ch, int note, int8_t v) noexcept
    {
        const bool was = sent[ch][note] != kNone, now = v != kNone;
        recorded += (int) now - (int) was;
        sent[ch][note] = v;
    }
};
} // namespace s2t
