/* UNGETESTET – siehe WgBluetoothMidi.h */
#include "WgBluetoothMidi.h"

using namespace Osp::Base;
using namespace Osp::Net::Bluetooth;

WgBluetoothMidi::WgBluetoothMidi()
    : __pEngine(null), __pAcceptor(null), __connected(false)
{
}

WgBluetoothMidi::~WgBluetoothMidi()
{
    Stop();
    delete __pAcceptor;
}

result WgBluetoothMidi::Construct(wg::Engine* pEngine)
{
    __pEngine = pEngine;
    __pAcceptor = new BluetoothSppAcceptor();
    return __pAcceptor->Construct(*this);
}

result WgBluetoothMidi::Start()
{
    /* Bluetooth muss in den Einstellungen eingeschaltet und das Gerät
       mit der Gegenstelle gekoppelt sein.
       Standard-SPP-UUID 00001101-0000-1000-8000-00805F9B34FB.
       PRÜFEN: Konstantenname im SDK (BT_SVC_UUID_SPP) bzw. wie UuId
       erzeugt wird, unterscheidet sich zwischen bada 1.x-Versionen. */
    result r = __pAcceptor->StartService(BT_SVC_UUID_SPP);
    if (IsFailed(r)) AppLog("SPP StartService fehlgeschlagen: %s", GetErrorMessage(r));
    return r;
}

void WgBluetoothMidi::Stop()
{
    if (!__pAcceptor) return;
    if (__connected) __pAcceptor->Disconnect();
    __pAcceptor->StopService();
    __connected = false;
}

result WgBluetoothMidi::Send(const wg::u8* pBytes, int count)
{
    if (!__connected) return E_INVALID_STATE;
    ByteBuffer buf;
    buf.Construct(count);
    buf.SetArray(pBytes, 0, count);
    buf.Flip();
    return __pAcceptor->SendData(buf);
}

void WgBluetoothMidi::OnSppConnectionRequested(const BluetoothDevice& requester)
{
    if (IsFailed(__pAcceptor->AcceptConnection())) return;
    __connected = true;
    AppLog("Bluetooth-MIDI verbunden");
}

void WgBluetoothMidi::OnSppDisconnected(result r)
{
    __connected = false;
    __pEngine->midiPush(wg::MIDI_EXTERNAL, 0xB0);   /* All Notes Off, damit nichts hängt */
    __pEngine->midiPush(wg::MIDI_EXTERNAL, 123);
    __pEngine->midiPush(wg::MIDI_EXTERNAL, 0);
    AppLog("Bluetooth-MIDI getrennt");
}

void WgBluetoothMidi::OnSppDataReceived(ByteBuffer& buffer)
{
    const byte* p = buffer.GetPointer();
    int n = buffer.GetLimit();
    for (int i = buffer.GetPosition(); i < n; ++i)
        __pEngine->midiPush(wg::MIDI_EXTERNAL, p[i]);
}
