#include "Lang.h"
#include "Mp3Encoder.h"

#if JUCE_WINDOWS
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #include <wrl/client.h>
 #pragma comment (lib, "mfplat.lib")
 #pragma comment (lib, "mfreadwrite.lib")
 #pragma comment (lib, "mfuuid.lib")
 #pragma comment (lib, "ole32.lib")
#endif

namespace s2t
{
bool encodeMp3 (const juce::File& src, const juce::File& dst, int kbps, juce::String& error,
                const std::function<void (float)>& progress)
{
#if JUCE_WINDOWS
    using Microsoft::WRL::ComPtr;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (src));
    if (rd == nullptr) { error = s2t::tr ("No se pudo leer la grabación."); return false; }

    const int sr = (int) rd->sampleRate;
    if (sr != 32000 && sr != 44100 && sr != 48000)
    {
        error = s2t::tr ("El MP3 solo admite 32, 44,1 o 48 kHz (la grabación es de ") + juce::String (sr) + " Hz). Exporta a WAV.";
        return false;
    }
    if (kbps != 128 && kbps != 192 && kbps != 256 && kbps != 320) kbps = 192;

    const bool comOk = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
    const bool mfOk = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
    auto cleanup = [&] { if (mfOk) MFShutdown(); if (comOk) CoUninitialize(); };

    auto fail = [&] (const char* what, HRESULT hr)
    {
        error = juce::String::fromUTF8 (what) + " (0x" + juce::String::toHexString ((int) hr) + ")";
        cleanup();
        return false;
    };

    dst.deleteFile();
    ComPtr<IMFSinkWriter> sw;
    ComPtr<IMFAttributes> attrs;
    MFCreateAttributes (&attrs, 1);
    attrs->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MP3);
    HRESULT hr = MFCreateSinkWriterFromURL (dst.getFullPathName().toWideCharPointer(), nullptr, attrs.Get(), &sw);
    if (FAILED (hr)) return fail ("No se pudo crear el archivo MP3 (¿falta el codificador MP3 de Windows?)", hr);

    ComPtr<IMFMediaType> outT, inT;
    MFCreateMediaType (&outT);
    outT->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    outT->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_MP3);
    outT->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) sr);
    outT->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
    outT->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) (kbps * 125));
    outT->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);

    DWORD stream = 0;
    hr = sw->AddStream (outT.Get(), &stream);
    if (FAILED (hr)) return fail ("El codificador MP3 de Windows no está disponible", hr);

    MFCreateMediaType (&inT);
    inT->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    inT->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
    inT->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    inT->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) sr);
    inT->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
    inT->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    inT->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) (sr * 4));
    hr = sw->SetInputMediaType (stream, inT.Get(), nullptr);
    if (FAILED (hr)) return fail ("Formato de entrada no admitido por el codificador", hr);
    hr = sw->BeginWriting();
    if (FAILED (hr)) return fail ("No se pudo iniciar la codificación", hr);

    constexpr int chunk = 4608;
    juce::AudioBuffer<float> buf (2, chunk);
    std::vector<int16_t> pcm ((size_t) chunk * 2);
    const juce::int64 total = rd->lengthInSamples;

    for (juce::int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) juce::jmin ((juce::int64) chunk, total - pos);
        buf.clear();
        rd->read (&buf, 0, n, pos, true, true);
        if (rd->numChannels == 1) buf.copyFrom (1, 0, buf, 0, 0, n);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                pcm[(size_t) (i * 2 + c)] = (int16_t) juce::jlimit (-32768.0f, 32767.0f, buf.getSample (c, i) * 32767.0f);

        ComPtr<IMFMediaBuffer> mb;
        ComPtr<IMFSample> sample;
        const DWORD bytes = (DWORD) n * 4;
        MFCreateMemoryBuffer (bytes, &mb);
        BYTE* dest = nullptr;
        mb->Lock (&dest, nullptr, nullptr);
        std::memcpy (dest, pcm.data(), bytes);
        mb->Unlock();
        mb->SetCurrentLength (bytes);
        MFCreateSample (&sample);
        sample->AddBuffer (mb.Get());
        sample->SetSampleTime (pos * 10000000LL / sr);
        sample->SetSampleDuration ((LONGLONG) n * 10000000LL / sr);
        hr = sw->WriteSample (stream, sample.Get());
        if (FAILED (hr)) return fail ("Error al codificar", hr);
        if (progress) progress ((float) pos / (float) juce::jmax ((juce::int64) 1, total));
    }

    hr = sw->Finalize();
    cleanup();
    if (FAILED (hr)) { error = "No se pudo finalizar el MP3."; return false; }
    return true;
#else
    juce::ignoreUnused (src, dst, kbps, progress);
    error = "MP3 no disponible en esta plataforma.";
    return false;
#endif
}
}
