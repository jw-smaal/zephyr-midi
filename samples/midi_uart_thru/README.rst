MIDI UART Thru Sample
=====================

Overview
--------

Minimal sample demonstrating the ``zephyr,midi-uart`` driver and
``<zephyr/drivers/midi.h>`` API. Every Universal MIDI Packet received on the
``midi0`` MIDI IN port (UART RX) is forwarded to the ``midi0`` MIDI OUT port
(UART TX), acting as a pass-through (software MIDI THRU); transmission errors
are logged to the console.

This sample is intentionally minimal and produces no console output during
normal operation. It is intended to illustrate how MIDI 1.0 serial UART data
is represented internally as Universal MIDI Packets (UMP) so that it can be
routed transparently to other MIDI transports (such as USB MIDI or BLE MIDI)
using the same ``midi_send()`` API.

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

Verified Boards
---------------

Hardware-verified on the following boards:

* ``frdm_mcxc242``
* ``frdm_mcxc444``
* ``frdm_mcxe31b``
* ``frdm_mcxn947/mcxn947/cpu0``
* ``frdm_rw612``
