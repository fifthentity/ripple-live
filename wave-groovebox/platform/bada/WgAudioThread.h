/*
 * bada 1.2 – Audio-Ausgabe für die Wave Groovebox.
 *
 * UNGETESTET: geschrieben nach der bada-1.x-API-Doku (Osp::Media::AudioOut),
 * ohne Zugriff auf SDK/Gerät. Methodennamen/Signaturen beim ersten
 * Kompilieren gegen die SDK-Header prüfen.
 *
 * Aufbau:
 *  - Eigener, ereignisgesteuerter Thread mit hoher Priorität. AudioOut wird
 *    IN diesem Thread erzeugt, damit die Callbacks hier ankommen und nicht
 *    im UI-Thread (sonst Aussetzer bei jeder UI-Animation).
 *  - 3 Puffer im Umlauf; bei OnAudioOutBufferEndReached wird der fertige
 *    Puffer neu gerendert und wieder eingereiht.
 *  - 44,1 kHz, Stereo, 16 Bit (mehr bietet AudioOut unter bada 1.2 nicht),
 *    Engine rechnet intern 32-Bit-Float, Wandlung mit TPDF-Dither.
 *  - Ausgabe geht automatisch an den 3,5-mm-Kopfhörerausgang, sobald ein
 *    Kopfhörer steckt; bei verbundenem A2DP-Headset routet bada dorthin
 *    (dann aber mit deutlich höherer Latenz).
 */
#ifndef WG_AUDIO_THREAD_H
#define WG_AUDIO_THREAD_H

#include <FBase.h>
#include <FMedia.h>
#include "../../engine/wg_engine.h"

class WgAudioThread
    : public Osp::Base::Runtime::Thread
    , public Osp::Media::IAudioOutEventListener
{
public:
    enum { SAMPLE_RATE = 44100, BUFFER_COUNT = 3, FRAMES_PER_BUFFER = 1024 };

    WgAudioThread();
    virtual ~WgAudioThread();

    /* engine muss vorher mit init(44100) initialisiert sein */
    result Construct(wg::Engine* pEngine);

    /* Thread */
    virtual bool OnStart(void);
    virtual void OnStop(void);

    /* IAudioOutEventListener */
    virtual void OnAudioOutBufferEndReached(Osp::Media::AudioOut& src);
    virtual void OnAudioOutInterrupted(Osp::Media::AudioOut& src);
    virtual void OnAudioOutReleased(Osp::Media::AudioOut& src);

private:
    void RenderInto(Osp::Base::ByteBuffer& buf);

    wg::Engine*             __pEngine;
    Osp::Media::AudioOut*   __pAudioOut;
    Osp::Base::ByteBuffer   __buffers[BUFFER_COUNT];
    int                     __next;
    int                     __frames;
    float*                  __pMix;     /* float, stereo interleaved */
    wg::s16*                __pPcm;     /* 16 Bit, stereo interleaved */
    wg::u32                 __dither;
};

#endif
