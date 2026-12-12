MIDI UART Hardware Loopback Sample
==================================

Overview
--------

Self-checking hardware loopback sample for the ``zephyr,midi-uart`` driver and
MIDI 1.0 UMP translation layer. With MIDI OUT connected directly to MIDI IN,
the board transmits and verifies:

1. Short (4-byte), exact 6-byte, and multi-packet (13-byte) SysEx7 framing.
2. TX running status (count-based and timeout-based refresh), 14-bit Pitch
   Bend and Song Position Pointer encoding, System Common running status
   cancellation, and Note On velocity-0 to Note Off conversion.
3. System Real-Time Timing Clock (``0xF8``) preemption interleaved mid-SysEx
   and mid-Note-On on the serial wire.
4. Zero RX, TX, and real-time TX buffer overruns.

Wiring (FRDM-MCXE31B)
---------------------

* Connect MIDI OUT to MIDI IN with a MIDI cable (or jumper Arduino ``D1`` /
  ``PTA9`` directly to ``D0`` / ``PTA8`` for TTL-level loopback).
* **Console**: ``LPUART5`` (``PTE3``/``PTE14``) via the onboard debugger VCOM
  at 115200 baud.

Building
--------

With ``zephyr-midi`` in your ``west.yml`` manifest, run ``west build`` from
this sample directory:

.. code-block:: sh

   west build -b frdm_mcxe31b -p always

Verified Boards
---------------

Hardware-verified (all 4 loopback tests passing with zero overruns) on the
following boards:

* ``frdm_mcxc242``
* ``frdm_mcxc444``
* ``frdm_mcxe31b``
* ``frdm_mcxn947/mcxn947/cpu0``
* ``frdm_rw612``
