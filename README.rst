zephyr-midi
===========

Zephyr module for building MIDI 1.0 serial (DIN / UART) instruments,
controllers, monitors, and clock devices using Zephyr's Universal MIDI Packet
(``struct midi_ump``) types.

What You Can Build With This Module
-----------------------------------

* **DIN / UART MIDI devices** (``drivers/midi``): Send and receive MIDI 1.0
  messages over a 31250 baud UART using ``<zephyr/drivers/midi.h>``.
* **MIDI 1.0 byte-stream translation** (``lib/midi2``): Translate between
  serial MIDI 1.0 byte streams (running status, interleaved System Real-Time,
  System Common, and SysEx) and ``struct midi_ump`` packets using
  ``<zephyr/audio/midi1_ump.h>``.
* **UMP message dispatch** (``lib/midi_msg``): Route incoming ``struct midi_ump``
  packets (from UART, USB MIDI, or network MIDI) to per-message application
  callbacks using ``<zephyr/audio/midi_msg.h>``.
* **MIDI clock generators and tempo trackers** (``drivers/midi_clock``):
  Generate 24 PPQN master clocks or measure external MIDI clock tempo using
  hardware counters via ``<zephyr/drivers/midi_clock/*.h>``.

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

Devicetree Example
------------------

Attach a MIDI port as a child node of a 31250 baud UART:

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

Samples
-------

* ``samples/midi_uart_thru``: Forward incoming MIDI IN messages to MIDI OUT (software MIDI THRU).
* ``samples/midi_uart_dump``: Print incoming MIDI messages to the console.
* ``samples/midi_uart_loopback``: Loopback test between TX and RX.
* ``samples/clock_generator``: Output a 120.00 BPM MIDI clock on ``midi0``.
* ``samples/clock_measurement``: Measure external MIDI clock BPM on ``midi0``.

Running the Tests
-----------------

With ``zephyr-midi`` in your ``west.yml`` manifest:

.. code-block:: console

   west build -b qemu_cortex_m3 -p always tests/lib/midi1_ump && west build -t run
   west build -b qemu_cortex_m3 -p always tests/lib/midi_msg && west build -t run
   west build -b qemu_cortex_m3 -p always tests/drivers/midi_uart && west build -t run
   west build -b qemu_cortex_m0 -p always tests/drivers/midi_clock && west build -t run
