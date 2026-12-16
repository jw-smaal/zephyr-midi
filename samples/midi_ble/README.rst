BLE-MIDI 1.0 Peripheral Sample
##############################

Overview
********

Exposes a BLE-MIDI 1.0 (MMA/AMEI RP-052) peripheral over Bluetooth LE using
the generic Zephyr MIDI driver API (``<zephyr/drivers/midi.h>``).

- **Advertising**: Advertises the standard BLE-MIDI Service UUID
  (``03B80E5A-EDE8-4B33-A751-6CE34EC4C700``) and restarts advertising
  automatically after a Central disconnects.
- **Blue LED (``led0``) — BLE link & traffic**:
  Slow blink (500 ms) while advertising and ready to connect; steady on when
  connected; brief blink-off (50 ms) on BLE-MIDI TX or RX traffic.
- **RGB PWM LED (``red-pwm-led``, ``green-pwm-led``, ``blue-pwm-led``) —
  incoming MIDI type**:

  - Note On (velocity > 0): **Green** (brightness scaled by velocity);
    Note Off turns the LED off.
  - Control Change, Pitch Bend, Aftertouch: **Blue** (120 ms pulse).
  - Program Change: **Cyan** (150 ms pulse).
  - SysEx7 (MT=3): **Magenta** (150 ms pulse).
  - System Common / Transport (excluding 24 PPQN Clock and Active Sensing):
    **Red** (150 ms pulse).

- **Button (``sw0``, SW2 on ``frdm_mcxw72``)**:
  Pressing sends Note On (Middle C, note 60, velocity 100); releasing sends
  Note Off.

Requirements
************

- A Zephyr board with Bluetooth LE Peripheral support (for example
  ``frdm_mcxw72``, ``frdm_mcxw71``, or ``frdm_rw612``).
- A BLE-MIDI Central such as macOS (Audio MIDI Setup -> Window -> Show MIDI
  Studio -> Bluetooth), iOS, or Linux BlueZ.

Building and Flashing
*********************

With ``zephyr-midi`` listed in your ``west.yml`` manifest:

.. code-block:: console

   west build -b frdm_mcxw72 -p always samples/midi_ble
   west flash
