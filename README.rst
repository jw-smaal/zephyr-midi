zephyr-midi
===========

Out-of-tree Zephyr module providing MIDI 1.0 Universal MIDI Packet (UMP)
support and a UART MIDI 1.0 device driver built on Zephyr's existing
``<zephyr/audio/midi.h>`` definitions.

Scope
-----

This module is structured to match upstream Zephyr directory conventions and
currently includes:

* ``lib/midi1``: Transport-independent MIDI 1.0 byte-stream to/from
  ``struct midi_ump`` translation supporting running status, interleaved System
  Real-Time messages, System Common messages, and SysEx7 (MT=3) framing.
* ``drivers/midi``: Generic ``DEVICE_API(midi, ...)`` driver interface and an
  interrupt-driven UART MIDI 1.0 backend (``zephyr,midi-uart``).
* ``tests/``: ``ztest`` suites for MIDI 1.0 UMP support and the UART driver.
* ``samples/midi_uart_echo``: Minimal serial MIDI echo application.

Clock generation, clock measurement, and music-theory utilities are
deliberately excluded from this core module.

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

Pass this directory via ``ZEPHYR_EXTRA_MODULES`` when building with ``west``:

.. code-block:: sh

   west build -b qemu_cortex_m3 -p always \
       WORK-GIT/zephyr-midi/tests/lib/midi1_ump \
       -- -DZEPHYR_EXTRA_MODULES=/Users/smaal/zephyrproject4.4.5/WORK-GIT/zephyr-midi
   west build -t run

   west build -b qemu_cortex_m3 -p always \
       WORK-GIT/zephyr-midi/tests/drivers/midi_uart \
       -- -DZEPHYR_EXTRA_MODULES=/Users/smaal/zephyrproject4.4.5/WORK-GIT/zephyr-midi
   west build -t run
