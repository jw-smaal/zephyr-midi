MIDI Clock Generator Sample
###########################

Overview
********

Turns a Zephyr board into a 120.00 BPM master MIDI clock. A hardware counter
drives a 24 PPQN callback (48 Hz, 20.833 ms period) that transmits a ``0xF8``
MIDI Timing Clock byte over a 31250 baud UART.

Because the generator only invokes a callback on each pulse, the same setup
can be extended to route clock simultaneously to multiple DIN MIDI outputs,
MIDI 2.0 UMP streams, or a GPIO pin for analogue and modular synthesisers.

Requirements
************

- A board with a hardware timer supported by the Zephyr Counter API.
- A UART configured at 31250 baud (8N1) aliased as ``midi-uart`` (see
  :file:`boards/frdm_mcxc242.overlay` for an example using ``lpuart1`` and
  ``pit0_channel0``).
- A MIDI OUT interface, or an oscilloscope / logic analyser on the UART TX
  pin.

Building and Flashing
*********************

From the ``midi_clock`` module directory:

.. code-block:: console

   west build -b frdm_mcxc242 -p always samples/clock_generator
   west flash

Expected Output
***************

.. code-block:: console

   [00:00:00.001,000] <inf> midi_clock_gen_sample: MIDI clock generator started at 120.00 BPM (24 PPQN)

The ``midi-uart`` TX line outputs ``0xF8`` bytes at 48 Hz.
