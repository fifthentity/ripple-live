#!/usr/bin/env python3
"""
Bluetooth-SPP <-> MIDI-Bridge für den PC.

Das Wave bietet einen SPP-Dienst an (WgBluetoothMidi). Nach dem Koppeln
erscheint er am PC als serieller Port (Windows: COMx, Linux: /dev/rfcommN,
macOS: /dev/tty.<Name>). Dieses Skript leitet einen MIDI-Eingang (Keyboard,
DAW über virtuellen Port) roh als Bytes an diesen Port weiter.

  pip install pyserial python-rtmidi
  python3 spp_midi_bridge.py --list
  python3 spp_midi_bridge.py --port COM7 --midi "Mein Keyboard"
  python3 spp_midi_bridge.py --port /dev/rfcomm0 --virtual   # DAW sendet an "Wave Groovebox"

--virtual geht nur unter Linux/macOS; unter Windows einen Loopback-Port
(z.B. loopMIDI) anlegen und mit --midi auswählen.
"""
import argparse
import sys
import time

import rtmidi
import serial


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="MIDI-Eingänge auflisten")
    ap.add_argument("--port", help="serieller Port des gekoppelten Wave")
    ap.add_argument("--midi", help="Teil des Namens des MIDI-Eingangs")
    ap.add_argument("--virtual", action="store_true", help="virtuellen MIDI-Port 'Wave Groovebox' anlegen")
    ap.add_argument("--no-clock", action="store_true", help="MIDI-Clock nicht weiterleiten")
    a = ap.parse_args()

    midi_in = rtmidi.MidiIn()
    midi_in.ignore_types(sysex=True, timing=a.no_clock, active_sense=True)
    ports = midi_in.get_ports()
    if a.list or not a.port:
        print("MIDI-Eingänge:")
        for i, p in enumerate(ports):
            print(f"  [{i}] {p}")
        return

    if a.virtual:
        midi_in.open_virtual_port("Wave Groovebox")
        print("Virtueller MIDI-Port 'Wave Groovebox' angelegt")
    else:
        match = [i for i, p in enumerate(ports) if a.midi and a.midi.lower() in p.lower()]
        if not match:
            sys.exit("MIDI-Eingang nicht gefunden, siehe --list")
        midi_in.open_port(match[0])
        print("MIDI-Eingang:", ports[match[0]])

    # Die Baudrate ist bei SPP bedeutungslos (virtuelles Kabel), muss aber gesetzt sein.
    ser = serial.Serial(a.port, 115200, timeout=0)
    print("Verbunden mit", a.port, "– Strg+C beendet")

    def on_msg(event, _data=None):
        msg, _dt = event
        ser.write(bytes(msg))

    midi_in.set_callback(on_msg)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass
    finally:
        midi_in.close_port()
        ser.close()


if __name__ == "__main__":
    main()
