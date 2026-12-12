MIDI Clock Generator Sample
###########################

Overview
********

Outputs a 120.00 BPM MIDI timing clock (24 PPQN, 48 Hz) on a MIDI OUT port to
synchronise external synthesisers, drum machines, or sequencers.

Requirements
************

- A board with a hardware counter supported by Zephyr.
- A UART configured at 31250 baud (8N1) with a ``zephyr,midi-uart`` child node
  labelled ``midi0`` (see :file:`boards/frdm_mcxc242.overlay`).
- A MIDI OUT interface, or an oscilloscope / logic analyser on the UART TX pin.

Building and Flashing
*********************

With ``zephyr-midi`` listed in your ``west.yml`` manifest:

.. code-block:: console

   west build -b frdm_mcxc242 -p always samples/clock_generator
   west flash

Expected Output
***************

.. code-block:: console

   [00:00:00.001,000] <inf> midi_clock_gen_sample: MIDI clock generator started at 120.00 BPM (24 PPQN)

The ``midi0`` TX pin outputs ``0xF8`` timing clock bytes at 48 Hz.

Verified Boards
***************

Hardware-verified at 120.00 BPM on the following boards:

- ``frdm_mcxc242``
- ``frdm_mcxc444``
- ``frdm_mcxe31b``
- ``frdm_mcxn947/mcxn947/cpu0``
- ``frdm_rw612``

