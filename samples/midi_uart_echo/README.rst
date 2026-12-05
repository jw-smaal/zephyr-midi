MIDI UART Echo Sample
=====================

Overview
--------

Minimal sample demonstrating the ``zephyr,midi-uart`` driver and
``<zephyr/drivers/midi.h>`` API. Every Universal MIDI Packet received on
``midi0`` is logged and transmitted back on the same interface.

Building
--------

.. code-block:: sh

   west build -b qemu_cortex_m3 -p always \
       WORK-GIT/zephyr-midi/samples/midi_uart_echo \
       -- -DZEPHYR_EXTRA_MODULES=/Users/smaal/zephyrproject4.4.5/WORK-GIT/zephyr-midi
