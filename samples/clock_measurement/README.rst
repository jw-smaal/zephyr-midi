MIDI Clock Measurement Sample
#############################

Overview
********

Measures the tempo and timing jitter of an external MIDI clock source (such as
a DAW, drum machine, or a second board running :file:`samples/clock_generator`)
connected to MIDI IN.

- Logs the block-averaged BPM on initial lock and whenever the measured tempo
  shifts by at least 0.50 BPM.
- Records pulse-to-pulse interval statistics over each 768-pulse window
  (8 bars at 24 PPQN) and logs mean, min, max, peak-to-peak jitter, RMS
  jitter, and maximum adjacent pulse delta in microseconds.
- Resets the measurement window on incoming MIDI Start (``0xFA``), Continue
  (``0xFB``), or Stop (``0xFC``) messages so pauses between transport runs do
  not skew the next jitter summary.

Requirements
************

- A board with a hardware counter supported by Zephyr.
- A UART configured at 31250 baud (8N1) with a ``zephyr,midi-uart`` child node
  labelled ``midi0`` (see :file:`boards/frdm_mcxc242.overlay`).
- An external MIDI clock source connected to the MIDI IN port.

Building and Flashing
*********************

With ``zephyr-midi`` listed in your ``west.yml`` manifest:

.. code-block:: console

   west build -b frdm_mcxc242 -p always samples/clock_measurement
   west flash

Expected Output
***************

Once enough pulses have been received to fill the averaging window, the console
prints the measured tempo on initial lock (or on >= 0.50 BPM changes), followed
by a jitter summary every 768 intervals (8 bars):

.. code-block:: console

   [00:00:00.001,000] <inf> midi_clock_meas_sample: Listening for incoming MIDI clock pulses (24 PPQN)
   [00:00:00.251,000] <inf> midi_clock_meas_sample: Measured incoming clock: 120.00 BPM
   [00:00:16.001,000] <inf> midi_clock_meas_sample: Clock stats (120.00 BPM, n=768): mean=20833us min=20790us max=20875us p2p=85us rms=21us adj_max=60us

Verified Boards
***************

Hardware-verified on the following boards:

- ``frdm_mcxc242``
- ``frdm_mcxc444``
- ``frdm_mcxe31b``
- ``frdm_mcxn947/mcxn947/cpu0``
- ``frdm_rw612``

