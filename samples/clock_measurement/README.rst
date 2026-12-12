MIDI Clock Measurement Sample
#############################

Overview
********

Tracks the tempo of an external MIDI clock source such as a DAW, drum machine,
or a second board running :file:`samples/clock_generator`. Each incoming
``0xF8`` byte on ``midi-uart`` is fed into the measurement driver, which
timestamps the pulse against a free-running hardware counter and logs the
averaged BPM whenever it changes.

This pattern forms the input stage for a MIDI-synced sequencer, arpeggiator,
delay time tracker, or a clock-to-CV/gate bridge for modular gear.

Requirements
************

- A board with a hardware timer supported by the Zephyr Counter API.
- An interrupt-driven UART configured at 31250 baud (8N1) aliased as
  ``midi-uart`` (see :file:`boards/frdm_mcxc242.overlay` for an example using
  ``lpuart1`` and ``pit0_channel1``).
- An external MIDI clock source connected to the UART RX pin.

Building and Flashing
*********************

From the ``midi_clock`` module directory:

.. code-block:: console

   west build -b frdm_mcxc242 -p always samples/clock_measurement
   west flash

Expected Output
***************

Once enough consecutive pulses have been received to fill the averaging
window, the console logs the tracked tempo whenever it changes:

.. code-block:: console

   [00:00:00.001,000] <inf> midi_clock_meas_sample: Listening for incoming MIDI clock pulses (24 PPQN)
   [00:00:00.251,000] <inf> midi_clock_meas_sample: Measured incoming clock: 120.00 BPM
