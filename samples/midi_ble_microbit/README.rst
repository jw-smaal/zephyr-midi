BBC micro:bit v2 BLE-MIDI Piezo Sample
######################################

Overview
********

Receives MIDI 1.0 notes over Bluetooth LE (MMA/AMEI RP-052) via the
``midi_ble`` driver and plays them on the BBC micro:bit v2 onboard piezo
buzzer (``DT_ALIAS(buzzer0)``).

- Uses ``harm_note_to_freq()`` from ``<zephyr/midi1/note.h>`` (backed by the
  128-entry ``midi_freq_table`` lookup table) to compute the PWM period.
- Monophonic last-note-priority note stack (16 notes) for legato playing.
- Handles Note On, Note Off, CC 120 (All Sound Off), CC 123 (All Notes Off),
  and automatic silence on BLE disconnect.

Requirements
************

- BBC micro:bit v2 (``bbc_microbit_v2``).
- A BLE-MIDI Central such as macOS (Audio MIDI Setup -> Window -> Show MIDI
  Studio -> Bluetooth), iOS, or Linux BlueZ.

Building and Flashing
*********************

Run from the ``zephyr-midi`` repository directory with ``zephyr-midi`` listed
in your ``west.yml`` manifest:

.. code-block:: console

   west build -b bbc_microbit_v2 -p always samples/midi_ble_microbit
   west flash

If ``zephyr-midi`` is cloned outside ``west.yml``:

.. code-block:: console

   west build -b bbc_microbit_v2 -p always samples/midi_ble_microbit -- -DZEPHYR_EXTRA_MODULES="$PWD"
   west flash

To disable the RX timestamp playout buffer and deliver decoded UMPs directly
from the Bluetooth RX thread:

.. code-block:: console

   west build -b bbc_microbit_v2 -p always samples/midi_ble_microbit -- -DCONFIG_MIDI_BLE_RX_PLAYOUT=n
   west flash
