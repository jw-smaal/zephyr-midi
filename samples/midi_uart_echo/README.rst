MIDI UART Echo Sample
=====================

Overview
--------

Minimal sample demonstrating the ``zephyr,midi-uart`` driver and
``<zephyr/drivers/midi.h>`` API. Every Universal MIDI Packet received on
``midi0`` is transmitted back on the same interface; transmission errors are
logged to the console.

Wiring (FRDM-MCXE31B)
---------------------

* **MIDI IN (LPUART2 RX)**: Arduino header ``D0`` (``PTA8``), 31250 baud 8N1.
* **MIDI OUT (LPUART2 TX)**: Arduino header ``D1`` (``PTA9``), 31250 baud 8N1.
* **Console**: ``LPUART5`` (``PTE3``/``PTE14``) via the onboard debugger VCOM
  at 115200 baud.

Building
--------

Run ``west build`` from this sample directory.

For NXP FRDM-MCXE31B:

.. code-block:: sh

   west build -b frdm_mcxe31b -p always \
       -- -DZEPHYR_EXTRA_MODULES="$PWD/../.."

For QEMU (Cortex-M3):

.. code-block:: sh

   west build -b qemu_cortex_m3 -p always \
       -- -DZEPHYR_EXTRA_MODULES="$PWD/../.."
