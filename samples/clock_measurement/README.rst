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

Metric Definitions
******************

- **RMS Jitter**: Root-mean-square deviation of pulse-to-pulse intervals around
  the window mean. Reflects typical timing spread; continuous quantisation or
  wobble raises this value, whereas isolated outliers have little effect.
- **Peak-to-Peak**: Difference between the longest and shortest pulse interval
  in the window (``max - min``). Captures the worst-case total spread,
  including single-pulse spikes.
- **Max Adjacent Delta**: Largest absolute difference between two consecutive
  pulse intervals (``max |t[i] - t[i-1]|``). Values close to Peak-to-Peak
  indicate abrupt tick-to-tick jitter rather than gradual tempo drift.

Measured Hardware Comparison
****************************

The table below summarises pulse-to-pulse jitter measured with this sample on a
crystal-clocked ``frdm_mcxe31b`` receiver over 768-interval (8-bar) windows via
DIN MIDI at 31250 baud (single-bit period = 32 us):

.. list-table::
   :header-rows: 1

   * - Clock Source
     - RMS Jitter
     - Peak-to-Peak
     - Max Adjacent Delta
   * - ``frdm_mcxe31b`` (16 MHz crystal, ``samples/clock_generator``)
     - 6 us
     - 35--39 us
     - 33--38 us
   * - ``frdm_mcxc242`` (48 MHz HIRC, ``samples/clock_generator``)
     - 6 us
     - 36--39 us
     - 35--37 us
   * - Arturia KeyStep Pro (steady state)
     - 6 us
     - 36 us
     - 34--35 us
   * - Korg opsix
     - 113--120 us
     - 496--596 us
     - 425--538 us
   * - Korg modwave
     - 122--133 us
     - 602--817 us
     - 516--796 us
   * - Korg SQ-1
     - 330 us
     - 1018 us
     - 1015 us
   * - Yamaha QY10
     - 371--386 us
     - 2192--2446 us
     - 2127--2377 us
   * - iOS BLE-MIDI -> ``frdm_mcxw72`` (RX playout on, 25 ms, clean window)
     - 426--435 us
     - 1238--1582 us
     - 1200--1456 us
   * - iOS BLE-MIDI -> ``nrf52dk/nrf52832`` (RX playout on, 25 ms, clean window)
     - 443--446 us
     - 1363--2099 us
     - 1151--1345 us
   * - iOS BLE-MIDI -> ``nrf5340dk/nrf5340/cpuapp`` (RX playout on, 25 ms, clean window)
     - 443--447 us
     - 1150--1155 us
     - 1121--1144 us
   * - iOS BLE-MIDI -> ``frdm_mcxw72`` (raw BLE arrival, playout off)
     - 1914--2179 us
     - 30007--54424 us
     - 15021--52078 us

Notes:

- The Zephyr hardware-counter clock generator (``samples/clock_generator`` on
  ``frdm_mcxe31b`` and ``frdm_mcxc242``) recorded the lowest jitter in this
  comparison (6 us RMS, 35--39 us peak-to-peak), sitting near the 32 us
  single-bit period floor of 31250 baud DIN MIDI. It matched the Arturia
  KeyStep Pro and produced roughly 20x to 60x lower RMS jitter than the
  tested synthesisers and step sequencers.
- Between two crystal-clocked ``frdm_mcxe31b`` boards running at 120.00 BPM for
  1 h 54 m (~330,000 pulses), cumulative relative drift was 34 ms (~5 ppm).
- The ``frdm_mcxc242`` internal 48 MHz HIRC oscillator has the same low
  pulse-to-pulse jitter as ``frdm_mcxe31b``, but exhibited a static tempo offset
  of +0.21 BPM at 120 BPM (~0.175%, within the +/-0.5% HIRC specification).
- The Korg SQ-1 intervals quantise to integer 1 ms ticks (26 ms / 27 ms at
  93 BPM).
- The BLE-MIDI rows were measured at 110 BPM with an iOS Central bridged to
  DIN MIDI OUT via ``samples/midi_ble`` on ``frdm_mcxw72``,
  ``nrf52dk/nrf52832``, and ``nrf5340dk/nrf5340/cpuapp``. With
  ``CONFIG_MIDI_BLE_RX_PLAYOUT=y`` (25 ms lookahead), clean 8-bar windows on
  all three boards sit at the 1 ms quantisation floor of RP-052 timestamps
  (~426--447 us RMS; theoretical floor ~445 us at 110 BPM); isolated RF
  retransmissions exceeding 25 ms cause a single-pulse excursion (up to
  ~21--28 ms peak-to-peak) and recover on the next pulse.

Verified Boards
***************

Hardware-verified on the following boards:

- ``frdm_mcxc242``
- ``frdm_mcxc444``
- ``frdm_mcxe31b``
- ``frdm_mcxn947/mcxn947/cpu0``
- ``frdm_rw612``

