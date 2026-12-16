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
- **Optional BLE <-> UART MIDI bridge**:
  Enabled by default whenever the board overlay defines a ``zephyr,midi-uart``
  node (``midi0``, as in :file:`boards/frdm_mcxw72.overlay`). Forwards all
  incoming BLE-MIDI UMP packets to ``midi0`` (DIN MIDI OUT) and forwards
  incoming DIN MIDI IN packets from ``midi0`` to the connected BLE-MIDI
  Central. Disable with ``-DCONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE=n``.
- **RX timestamp playout buffer**:
  Enabled by default (``CONFIG_MIDI_BLE_RX_PLAYOUT=y``, 25 ms lookahead) so
  incoming BLE-MIDI events are scheduled according to their 13-bit RP-052
  millisecond timestamps rather than raw BLE connection-interval bursts.
  Adjust lookahead with ``CONFIG_MIDI_BLE_RX_PLAYOUT_LOOKAHEAD_MS`` or disable
  with ``-DCONFIG_MIDI_BLE_RX_PLAYOUT=n``. BLE-to-UART clock receive and
  playout has been hardware-verified on ``frdm_mcxw72``; UART-to-BLE clock
  transmit has not yet been measured.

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

To enable the bidirectional BLE <-> UART MIDI bridge (using Arduino D0/D1 on
``frdm_mcxw72``):

.. code-block:: console

   west build -b frdm_mcxw72 -p always samples/midi_ble -- -DCONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE=y
   west flash
