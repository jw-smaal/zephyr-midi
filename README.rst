zephyr-midi
===========

Out-of-tree Zephyr module providing transport-independent MIDI Universal MIDI
Packet (UMP) message helpers, MIDI 1.0 serial byte-stream translation, and a
UART MIDI 1.0 device driver built on Zephyr's existing
``<zephyr/audio/midi.h>`` definitions.

Scope
-----

This module is structured to match upstream Zephyr directory conventions and
currently includes:

* ``lib/midi_msg`` (``<zephyr/audio/midi_msg.h>``): Transport-independent UMP
  message constructors, SysEx7 pack/unpack helpers, and a stateless callback
  dispatcher (``midi_msg_dispatch()``) usable with USB MIDI 2.0, Network
  MIDI 2.0, and UART MIDI.
* ``lib/midi2`` (``<zephyr/audio/midi1_ump.h>``): Transport-independent MIDI 1.0
  byte-stream to/from ``struct midi_ump`` translation supporting running status,
  interleaved System Real-Time messages, System Common messages, and SysEx7
  (MT=3) framing (aligned with upstream Zephyr PR #128374).
* ``drivers/midi``: Generic ``DEVICE_API(midi, ...)`` driver interface and an
  interrupt-driven UART MIDI 1.0 backend (``zephyr,midi-uart``, aligned with
  upstream Zephyr PR #128377).
* ``drivers/midi_clock`` (``<zephyr/drivers/midi_clock/*.h>``): Transport-agnostic
  MIDI clock generator (``zephyr,midi-clock-gen``), clock measurement
  (``zephyr,midi-clock-meas``), and fixed-point BPM/interval math helpers backed
  by Zephyr hardware counters.
* ``tests/``: ``ztest`` suites for ``midi_msg``, ``midi1_ump``, ``midi_uart``,
  and ``midi_clock``.
* ``samples/midi_uart_echo``: Minimal serial MIDI echo application.
* ``samples/midi_uart_dump``: Receive-only console dump of MIDI 1.0 wire bytes.
* ``samples/clock_generator`` and ``samples/clock_measurement``: Hardware
  counter MIDI clock generator and measurement samples.

Devicetree Usage
----------------

Declare the MIDI device as a child node of a UART controller configured for
31250 baud:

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

Building Tests and Samples
--------------------------

Pass the module root directory via ``ZEPHYR_EXTRA_MODULES`` when building with
``west``. Run ``west build`` from the target test or sample directory:

.. code-block:: sh

   cd tests/lib/midi_msg
   west build -b qemu_cortex_m3 -p always \
       -- -DZEPHYR_EXTRA_MODULES="$PWD/../../.."
   west build -t run

   cd ../../lib/midi1_ump
   west build -b qemu_cortex_m3 -p always \
       -- -DZEPHYR_EXTRA_MODULES="$PWD/../../.."
   west build -t run

   cd ../../drivers/midi_uart
   west build -b qemu_cortex_m3 -p always \
       -- -DZEPHYR_EXTRA_MODULES="$PWD/../../.."
   west build -t run
