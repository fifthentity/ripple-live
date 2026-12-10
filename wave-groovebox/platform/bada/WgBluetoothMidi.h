/*
 * bada 1.2 – MIDI über Bluetooth (Serial Port Profile, SPP).
 *
 * UNGETESTET: nach der bada-1.x-API-Doku (Osp::Net::Bluetooth) geschrieben.
 *
 * Warum SPP und nicht "Bluetooth-MIDI"?
 *   Der Standard BLE-MIDI braucht Bluetooth 4.0 Low Energy. Das Wave hat
 *   Bluetooth 3.0 ohne LE, und bada 1.2 bietet keine BLE-API. SPP ist ein
 *   virtuelles serielles Kabel; darüber laufen rohe MIDI-Bytes (31250-Baud-
 *   Protokoll ohne die Baudrate), wie bei einem DIN-MIDI-Kabel.
 *
 * Gegenstellen:
 *   - PC: tools/spp_midi_bridge.py (virtueller MIDI-Port <-> COM-Port)
 *   - Hardware: ESP32 (klassisches Bluetooth + SPP) mit DIN-MIDI-Buchse
 *
 * Die Bytes gehen als Quelle MIDI_EXTERNAL in die Engine (lock-freie Queue),
 * der Callback-Thread blockiert also nie den Audio-Thread.
 */
#ifndef WG_BLUETOOTH_MIDI_H
#define WG_BLUETOOTH_MIDI_H

#include <FBase.h>
#include <FNet.h>
#include "../../engine/wg_engine.h"

class WgBluetoothMidi
    : public Osp::Net::Bluetooth::IBluetoothSppAcceptorEventListener
{
public:
    WgBluetoothMidi();
    virtual ~WgBluetoothMidi();

    result Construct(wg::Engine* pEngine);
    result Start();     /* SPP-Dienst anbieten, auf Verbindung warten */
    void   Stop();
    bool   IsConnected() const { return __connected; }

    /* MIDI-Clock an die Gegenstelle senden (optional) */
    result Send(const wg::u8* pBytes, int count);

    /* IBluetoothSppAcceptorEventListener */
    virtual void OnSppConnectionRequested(const Osp::Net::Bluetooth::BluetoothDevice& requester);
    virtual void OnSppDisconnected(result r);
    virtual void OnSppDataReceived(Osp::Base::ByteBuffer& buffer);

private:
    wg::Engine*                                  __pEngine;
    Osp::Net::Bluetooth::BluetoothSppAcceptor*   __pAcceptor;
    bool                                         __connected;
};

#endif
