BLE-MIDI 1.0 Peripheral Sample
##############################

Overview
********

Exposes a BLE-MIDI 1.0 (MMA/AMEI RP-052) peripheral over Bluetooth LE using
the generic Zephyr MIDI subsystem API (``<zephyr/midi/midi.h>``).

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

- **Button (``sw0``)**:
  Pressing sends Note On (Middle C, note 60, velocity 100); releasing sends
  Note Off (SW2 on ``frdm_mcxw72``, Button 1 on ``nrf52dk`` and
  ``nrf5340dk``, Button A on ``bbc_microbit_v2``).
- **Optional BLE <-> UART MIDI bridge**:
  Enabled by default whenever the board overlay defines a ``zephyr,midi-uart``
  node (``midi0``). Forwards all incoming BLE-MIDI UMP packets to ``midi0``
  (DIN MIDI OUT) and forwards incoming DIN MIDI IN packets from ``midi0`` to
  the connected BLE-MIDI Central. Disable with
  ``-DCONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE=n``.

  - ``frdm_mcxw72`` (:file:`boards/frdm_mcxw72.overlay`): ``lpuart0`` on
    Arduino D0 (PTA16, RX) and D1 (PTA17, TX).
  - ``bbc_microbit_v2`` (:file:`boards/bbc_microbit_v2.overlay`): ``uart1``
    on edge connector rings P0 (P0.02, TX) and P1 (P0.03, RX) (BLE-MIDI
    verified; ``uart1`` DIN MIDI OUT/IN pending hardware verification).
  - ``nrf52dk/nrf52832`` (:file:`boards/nrf52dk_nrf52832.overlay`): ``uart0``
    on Arduino D0 (P0.11, RX) and D1 (P0.12, TX); console and logs are routed
    to SEGGER RTT (view with ``west rtt -r jlink``).
  - ``nrf5340dk/nrf5340/cpuapp``
    (:file:`boards/nrf5340dk_nrf5340_cpuapp.overlay`): ``uart2`` on P1.04
    (header D2, RX) and P1.05 (header D3, TX); ``uart0`` remains the USB-UART
    console and ``cpunet`` runs ``zephyr/samples/bluetooth/hci_ipc``.
- **RX timestamp playout buffer**:
  Enabled by default (``CONFIG_BT_MIDI_RX_PLAYOUT=y``, 25 ms lookahead) so
  incoming BLE-MIDI events are scheduled according to their 13-bit RP-052
  millisecond timestamps rather than raw BLE connection-interval bursts.
  Adjust lookahead with ``CONFIG_BT_MIDI_RX_PLAYOUT_LOOKAHEAD_MS`` or disable
  with ``-DCONFIG_BT_MIDI_RX_PLAYOUT=n``. BLE-to-UART clock receive and
  playout has been hardware-verified on ``frdm_mcxw72``, ``nrf52dk/nrf52832``,
  and ``nrf5340dk/nrf5340/cpuapp``; UART-to-BLE clock transmit has not yet
  been measured.

Connection Interval
*******************

RP-052 §4 recommends requesting a BLE connection interval of 15 ms or less,
using the lowest interval supported by both Central and Peripheral. By
default, ``bt_midi`` requests 15 ms to 30 ms
(``CONFIG_BT_MIDI_CONN_INTERVAL_MIN=12``,
``CONFIG_BT_MIDI_CONN_INTERVAL_MAX=24`` in 1.25 ms units); values down to
``6`` (7.5 ms) can be configured in ``prj.conf`` for Centrals that accept
shorter intervals. Note when testing against iOS: iOS may reject parameter
update requests below 15 ms or with a min/max span smaller than 15 ms, or
negotiate 30 ms under radio constraints.

The negotiated connection interval, peripheral latency, and supervision
timeout are logged by ``bt_midi`` on connect and on parameter updates.
Enabling ``CONFIG_BT_USER_CONN_PARAM_REJECTED=y`` in ``prj.conf`` also logs
parameter update rejections from the Central. If the negotiated interval
exceeds ``CONFIG_BT_MIDI_RX_PLAYOUT_LOOKAHEAD_MS`` (default 25 ms),
``bt_midi`` logs a warning so the lookahead can be raised (for example to
35 to 45 ms) in ``prj.conf``.

Requirements
************

- A Zephyr board with Bluetooth LE Peripheral support (tested builds:
  ``frdm_mcxw72``, ``nrf52dk/nrf52832``, ``nrf5340dk/nrf5340/cpuapp``, and
  ``bbc_microbit_v2``).
- A BLE-MIDI Central such as macOS (Audio MIDI Setup -> Window -> Show MIDI
  Studio -> Bluetooth), iOS, or Linux BlueZ.

Building and Flashing
*********************

Run the commands below from the ``zephyr-midi`` repository directory (with
``zephyr-midi`` listed in your ``west.yml`` manifest). If ``zephyr-midi`` is
cloned outside ``west.yml``, append ``-DZEPHYR_EXTRA_MODULES="$PWD"`` after
``--`` (for example,
``west build -b bbc_microbit_v2 -p always samples/midi_ble -- -DZEPHYR_EXTRA_MODULES="$PWD"``).

Zephyr 4.5 defaults Nordic DKs (``nrf52dk``, ``nrf5340dk``) to the ``nrfutil``
flash runner. Where ``nrfutil`` is not installed (for example, on Apple Silicon
macOS), pass ``-DBOARD_FLASH_RUNNER=jlink`` at build time (or
``west flash -r jlink`` / ``west flash -r nrfjprog``).

For ``frdm_mcxw72``:

.. code-block:: console

   west build -b frdm_mcxw72 -p always samples/midi_ble
   west flash

For ``nrf52dk/nrf52832`` and ``bbc_microbit_v2``:

.. code-block:: console

   west build -b nrf52dk/nrf52832 -p always samples/midi_ble -- -DBOARD_FLASH_RUNNER=jlink
   west flash

   west build -b bbc_microbit_v2 -p always samples/midi_ble
   west flash

For ``nrf5340dk`` (flash ``hci_ipc`` to the network core once, then build and
flash ``samples/midi_ble`` on the application core):

.. code-block:: console

   west build -b nrf5340dk/nrf5340/cpunet -p always "$ZEPHYR_BASE/samples/bluetooth/hci_ipc" -- -DBOARD_FLASH_RUNNER=jlink
   west flash

   west build -b nrf5340dk/nrf5340/cpuapp -p always samples/midi_ble -- -DBOARD_FLASH_RUNNER=jlink
   west flash

To disable the BLE <-> UART MIDI bridge on boards that define ``midi0``:

.. code-block:: console

   west build -b frdm_mcxw72 -p always samples/midi_ble -- -DCONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE=n
   west flash
