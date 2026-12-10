/* UNGETESTET – siehe WgAudioThread.h */
#include "WgAudioThread.h"

using namespace Osp::Base;
using namespace Osp::Base::Runtime;
using namespace Osp::Media;

WgAudioThread::WgAudioThread()
    : __pEngine(null), __pAudioOut(null), __next(0), __frames(FRAMES_PER_BUFFER),
      __pMix(null), __pPcm(null), __dither(0x1234567u)
{
}

WgAudioThread::~WgAudioThread()
{
    delete[] __pMix;
    delete[] __pPcm;
}

result WgAudioThread::Construct(wg::Engine* pEngine)
{
    __pEngine = pEngine;
    /* Ereignisgesteuerter Thread, damit AudioOut-Callbacks hier landen. */
    return Thread::Construct(THREAD_TYPE_EVENT_DRIVEN, DEFAULT_STACK_SIZE, THREAD_PRIORITY_HIGH);
}

bool WgAudioThread::OnStart(void)
{
    __pAudioOut = new AudioOut();
    result r = __pAudioOut->Construct(*this);
    if (IsFailed(r)) { AppLog("AudioOut::Construct fehlgeschlagen: %s", GetErrorMessage(r)); return false; }

    r = __pAudioOut->Prepare(AUDIO_TYPE_PCM_S16_LE, AUDIO_CHANNEL_TYPE_STEREO, SAMPLE_RATE);
    if (IsFailed(r)) { AppLog("AudioOut::Prepare fehlgeschlagen: %s", GetErrorMessage(r)); return false; }

    /* Puffergrösse: mindestens das, was das System verlangt.
       Kleinere Puffer = weniger Latenz, aber mehr Aussetzer-Risiko. */
    int minBytes = __pAudioOut->GetMinBufferSize();
    int bytes = __frames * 4;                       /* 2 Kanäle * 2 Byte */
    if (bytes < minBytes) { __frames = (minBytes + 3) / 4; bytes = __frames * 4; }
    AppLog("AudioOut: %d Frames pro Puffer (%d ms), min. %d Bytes",
           __frames, __frames * 1000 / SAMPLE_RATE, minBytes);

    __pMix = new float[__frames * 2];
    __pPcm = new wg::s16[__frames * 2];

    for (int i = 0; i < BUFFER_COUNT; ++i) {
        __buffers[i].Construct(bytes);
        RenderInto(__buffers[i]);
        __pAudioOut->WriteBuffer(__buffers[i]);
    }
    __next = 0;
    __pAudioOut->Start();
    return true;
}

void WgAudioThread::OnStop(void)
{
    if (__pAudioOut) {
        __pAudioOut->Stop();
        __pAudioOut->Unprepare();
        delete __pAudioOut;
        __pAudioOut = null;
    }
}

void WgAudioThread::RenderInto(ByteBuffer& buf)
{
    __pEngine->render(__pMix, __frames);
    wg::convertToS16(__pMix, __pPcm, __frames * 2, __dither);
    buf.Clear();
    buf.SetArray(reinterpret_cast<const byte*>(__pPcm), 0, __frames * 4);
    buf.Flip();
}

void WgAudioThread::OnAudioOutBufferEndReached(AudioOut& src)
{
    /* Der älteste Puffer ist abgespielt: neu füllen und hinten anstellen. */
    RenderInto(__buffers[__next]);
    src.WriteBuffer(__buffers[__next]);
    __next = (__next + 1) % BUFFER_COUNT;
}

void WgAudioThread::OnAudioOutInterrupted(AudioOut& src)
{
    /* z.B. eingehender Anruf: Sequencer anhalten */
    __pEngine->setPlaying(0);
}

void WgAudioThread::OnAudioOutReleased(AudioOut& src)
{
    /* Audio-Ressource zurück: Puffer neu einreihen und weiterspielen */
    for (int i = 0; i < BUFFER_COUNT; ++i) {
        RenderInto(__buffers[i]);
        src.WriteBuffer(__buffers[i]);
    }
    __next = 0;
    src.Start();
}
