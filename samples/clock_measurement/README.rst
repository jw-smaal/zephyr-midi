MIDI Clock Measurement Sample
#############################

Overview
********

Measures the tempo of an external MIDI clock source (such as a DAW, drum
machine, or a second board running :file:`samples/clock_generator`) connected
to MIDI IN and prints the BPM to the console whenever it changes.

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
prints the measured tempo whenever it changes:

.. code-block:: console

   [00:00:00.001,000] <inf> midi_clock_meas_sample: Listening for incoming MIDI clock pulses (24 PPQN)
   [00:00:00.251,000] <inf> midi_clock_meas_sample: Measured incoming clock: 120.00 BPM

Verified Boards
***************

Hardware-verified on the following boards:

- ``frdm_mcxc242``
- ``frdm_mcxc444``
- ``frdm_mcxe31b``
- ``frdm_mcxn947/mcxn947/cpu0``
- ``frdm_rw612``

