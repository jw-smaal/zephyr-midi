zephyr-midi
===========

Zephyr module for building MIDI 1.0 serial (DIN / UART) and Bluetooth LE
(BLE-MIDI) instruments, controllers, monitors, bridges, and clock devices
using Zephyr's Universal MIDI Packet (``struct midi_ump``) types.

.. note::

   This module is experimental and under active development whilst its
   components are being upstreamed to Zephyr RTOS. Public headers, APIs,
   Kconfig options, devicetree bindings, and directory paths are subject to
   change without notice as upstream reviews progress.

Module Components
-----------------

* **DIN / UART MIDI transport** (``subsys/midi``): Send and receive MIDI 1.0
  messages over a 31250 baud UART using ``<zephyr/midi/midi.h>``.
* **BLE-MIDI 1.0 GATT service and transport**
  (``subsys/bluetooth/services/midi``, ``subsys/midi``): Send and receive
  MIDI 1.0 messages over Bluetooth LE (MMA/AMEI RP-052) directly via
  ``<zephyr/bluetooth/services/midi.h>`` or through the generic
  ``<zephyr/midi/midi.h>`` API, with ISR-safe transmit queues, packet
  coalescing up to the link MTU, and an optional RX timestamp playout buffer
  (``CONFIG_BT_MIDI_RX_PLAYOUT``) with clock-skew tracking.
* **BLE-MIDI 1.0 packet framing** (``lib/ble_midi``): Encode and decode
  BLE-MIDI packets (13-bit timestamps, running status, and multi-packet
  SysEx) to and from ``struct midi_ump`` using ``<zephyr/audio/ble_midi.h>``.
* **MIDI 1.0 byte-stream translation** (``lib/midi2``): Translate between
  serial MIDI 1.0 byte streams (running status, interleaved System Real-Time,
  System Common, and SysEx) and ``struct midi_ump`` packets using
  ``<zephyr/audio/midi1_ump.h>``.
* **UMP message dispatch** (``lib/midi_msg``): Route incoming ``struct midi_ump``
  packets (from UART, BLE-MIDI, USB MIDI, or network MIDI) to per-message
  application callbacks using ``<zephyr/audio/midi_msg.h>``.
* **Port-oriented MIDI 1.0 helpers** (``<zephyr/audio/midi_port.h>``): Inline
  wrappers for sending Channel Voice (including 14-bit Control Change pairs)
  and System Real-Time messages on a bound ``struct midi_port`` using MIDI
  channels 1 to 16.
* **MIDI clock generators and tempo trackers** (``drivers/midi_clock``):
  Generate 24 PPQN master clocks or measure external MIDI clock tempo and
  timing jitter using hardware counters via ``<zephyr/drivers/midi_clock/*.h>``.
* **Harmony and note utilities** (``lib/harmonic``): Chord and scale
  recognition, note name formatting, and MIDI-to-frequency lookup tables via
  ``<zephyr/midi1/harmonic.h>``, ``<zephyr/midi1/note.h>``, and
  ``<zephyr/midi1/midi_freq_table.h>``.

Hardware Reference
------------------

MIDI 1.0 uses a 5 mA current loop. Most modern 3.3 V microcontrollers cannot
source or sink sufficient current on a UART TX pin to drive a MIDI OUT port
directly, so an external output buffer is required.

The ``documentation/`` directory includes a 3.3 V MIDI 1.0 DIN interface
schematic that uses a two-transistor output buffer stage for MIDI OUT and an
opto-isolated input for MIDI IN:

* ``documentation/MIDI1_interface_for_3v3.pdf`` (and ``.png``)
* ``documentation/MIDI1_arp_phase_shift.png``

.. warning::

   Most off-the-shelf Arduino MIDI shields are designed for 5 V logic only.
   Connecting a 5 V-only MIDI shield to a 3.3 V-only development board (such
   as the NXP FRDM series) can permanently damage the microcontroller. Verify
   that any shield or interface circuit operates at 3.3 V before connecting it.

Workspace Setup (west.yml)
--------------------------

Add ``zephyr-midi`` to your workspace ``west.yml`` manifest:

.. code-block:: yaml

   projects:
     - name: zephyr-midi
       url: https://github.com/jw-smaal/zephyr-midi
       revision: main
       path: modules/lib/zephyr-midi

Run ``west update``. West discovers ``zephyr/module.yml`` automatically, so no
extra CMake flags are needed when building applications, samples, or tests.

Quick Start
-----------

1. **Board overlay** (``boards/<board>.overlay`` or ``app.overlay``): attach a
   MIDI port as a child node of a 31250 baud UART:

   .. code-block:: dts

      &uart1 {
          current-speed = <31250>;
          status = "okay";

          midi0: midi {
              compatible = "zephyr,midi-uart";
              ump-group = <0>;
              status = "okay";
          };
      };

2. **Kconfig** (``prj.conf``): enable serial support and the MIDI subsystem
   with its UART transport:

   .. code-block:: ini

      CONFIG_SERIAL=y
      CONFIG_MIDI=y
      CONFIG_MIDI_UART=y

3. **Application** (``src/main.c``): send MIDI 1.0 messages using
   ``<zephyr/audio/midi_port.h>``:

   .. code-block:: c

      #include <errno.h>
      #include <zephyr/device.h>
      #include <zephyr/kernel.h>
      #include <zephyr/audio/midi_port.h>

      int main(void)
      {
          const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
          struct midi_port port;

          if (!device_is_ready(midi_dev)) {
              return -ENODEV;
          }

          /* Bind midi0 to MIDI channel 1 (channels are 1 to 16) */
          midi_port_init(&port, midi_dev, 1);

          /* Play middle C (note 60) at velocity 100, then release it */
          midi_port_note_on(&port, 60, 100);
          k_msleep(500);
          midi_port_note_off(&port, 60, 0);

          /* Send Control Change (CC 74 = 64) or switch to channel 2 */
          midi_port_control_change(&port, 74, 64);
          midi_port_set_channel(&port, 2);

          return 0;
      }

Sending MIDI Messages (midi_port.h)
-----------------------------------

If you just want to send notes or controller values without building UMP
packets by hand, include ``<zephyr/audio/midi_port.h>``. Pick your MIDI
device and channel (1 to 16) once, then call the short helper functions:

.. code-block:: c

   #include <zephyr/device.h>
   #include <zephyr/kernel.h>
   #include <zephyr/audio/midi_port.h>

   const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
   struct midi_port port;

   /* Bind midi0 to MIDI channel 1 (channels are 1 to 16) */
   midi_port_init(&port, midi_dev, 1);

   /* Play middle C (note 60) at velocity 100, then release it */
   midi_port_note_on(&port, 60, 100);
   k_msleep(500);
   midi_port_note_off(&port, 60, 0);

   /* Send Control Change (CC 74 = 64) or switch to channel 2 */
   midi_port_control_change(&port, 74, 64);
   midi_port_set_channel(&port, 2);

Other helpers in ``midi_port.h`` cover Program Change, Pitch Bend,
Aftertouch, All Notes Off, and Real-Time Clock / Start / Stop.

Samples
-------

Per-sample build and flash commands are documented in each sample's
``README.rst``.

Transport and clock samples (hardware-verified on ``frdm_mcxc242``,
``frdm_mcxc444``, ``frdm_mcxe31b``, ``frdm_mcxn947/mcxn947/cpu0``, and
``frdm_rw612``):

* ``samples/midi_uart_thru``: Forward incoming MIDI IN messages to MIDI OUT
  (software MIDI THRU).
* ``samples/midi_uart_dump``: Print incoming MIDI messages to the console.
* ``samples/midi_uart_loopback``: Self-checking hardware loopback test between
  MIDI OUT and MIDI IN.
* ``samples/midi_ble``: BLE-MIDI 1.0 peripheral with LED status, button
  trigger, and an optional two-way BLE-to-UART MIDI bridge (hardware-verified
  on ``frdm_mcxw72``, ``nrf52dk/nrf52832``, and ``nrf5340dk/nrf5340/cpuapp``).
* ``samples/clock_generator``: Output a 120.00 BPM MIDI clock on ``midi0``.
* ``samples/clock_measurement``: Measure external MIDI clock BPM and jitter on
  ``midi0``.

Application samples:

* ``samples/chord_display``: Real-time MIDI chord and scale analyser on a TFT
  LCD (``frdm_rw612`` with ``lcd_par_s035_spi``).
* ``samples/midi1_joystick``: Analogue joystick MIDI controller
  (``frdm_rw612``, ``frdm_mcxn947/mcxn947/cpu0``).
* ``samples/midi1_arp_phase_shift``: Phasing arpeggiator reference application
  targeting small-footprint MCUs (``frdm_mcxc242``).
* ``samples/midi_ble_microbit``: BLE-MIDI 1.0 monophonic piezo speaker sample
  using ``midi_freq_table`` (hardware-verified on ``bbc_microbit_v2``).
* ``samples/midi_ble_microbit_motion``: BLE-MIDI 1.0 single-CC motion
  controller (7-bit or 14-bit CC) using the onboard accelerometer with
  SMF power management (``bbc_microbit_v2``).

Hardware Showcase
-----------------

Real-time chord and scale analyser (``samples/chord_display`` on ``frdm_rw612``
with ``lcd_par_s035_spi``):

.. image:: documentation/chord_display.png
   :alt: Chord and scale analyser on FRDM-RW612 with TFT LCD
   :width: 500px

Analogue joystick MIDI controller (``samples/midi1_joystick``):

.. image:: documentation/midi1_joystick.png
   :alt: Analogue joystick MIDI controller
   :width: 400px

Phasing arpeggiator reference application (``samples/midi1_arp_phase_shift`` on
``frdm_mcxc242``):

.. image:: documentation/midi1_arp_phase_shift1.png
   :alt: Phasing arpeggiator hardware setup (view 1)
   :width: 400px

.. image:: documentation/midi1_arp_phase_shift2.png
   :alt: Phasing arpeggiator hardware setup (view 2)
   :width: 400px

Running the Tests
-----------------

With ``zephyr-midi`` in your ``west.yml`` manifest, run the full test suite
from the ``zephyr-midi`` repository directory using Twister:

.. code-block:: console

   west twister -T tests -p qemu_cortex_m3 -p qemu_cortex_m0 --integration

To run a single test suite (for example, the UART transport tests):

.. code-block:: console

   west twister -T tests/subsys/midi/midi_uart -p qemu_cortex_m3

Future Work
-----------

* **Shared RX playout for packetised MIDI transports (including optional
  Network MIDI 2.0 JR)**: ``subsys/bluetooth/services/midi/midi_playout.c``
  implements a
  fixed-lookahead RX playout buffer with minimum-offset and first-order
  clock-skew tracking for RP-052 13-bit (1 kHz) timestamps. Jitter Reduction
  (``UMP_MT_UTILITY`` JR Clock / JR Timestamp) is optional in the Network
  MIDI 2.0 (UDP) specification and is not yet implemented in Zephyr's in-tree
  ``subsys/net/lib/midi2`` library. Extracting the playout engine into a
  transport-neutral helper parameterised by timestamp width and tick frequency
  would allow BLE-MIDI (13-bit at 1 kHz), optional Network MIDI 2.0 JR
  (16-bit at 31.25 kHz), and other packetised transports to share timestamped
  RX de-jittering.
* **MIDI Clock PLL**: Pair ``midi_clock_meas`` with ``midi_clock_gen``
  (``midi_clock_gen_update_ticks()``) and a phase-locked loop to regenerate
  hardware-timed 24 PPQN clock output below the 1 ms BLE-MIDI timestamp
  quantisation floor.
* **Remaining hardware verification**: End-to-end UART-to-BLE MIDI clock
  transmit measurement, and ``uart1`` DIN MIDI OUT/IN verification on
  ``bbc_microbit_v2``.
