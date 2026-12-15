BLE-MIDI 1.0 Peripheral Sample
##############################

Overview
********

Exposes a BLE-MIDI 1.0 (MMA/AMEI RP-052) peripheral over Bluetooth LE using
the generic Zephyr MIDI driver API (``<zephyr/drivers/midi.h>``).

- Advertises the standard BLE-MIDI Service UUID
  (``03B80E5A-EDE8-4B33-A751-6CE34EC4C700``) and restarts advertising
  automatically after a Central disconnects.
- Pressing user button ``sw0`` (SW2 on ``frdm_mcxw72``) sends Note On (Middle
  C, note 60, velocity 100) and illuminates ``led0``; releasing it sends Note
  Off and turns ``led0`` off.
- Incoming MIDI Note On (velocity > 0) illuminates ``led0``; Note Off turns
  ``led0`` off. All incoming Channel Voice, System Common, and SysEx7 packets
  are logged.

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
