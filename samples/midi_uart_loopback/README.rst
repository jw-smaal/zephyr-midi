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
5. 512-byte sustained SysEx saturation with concurrent ISR-driven ``0xF8``
   Timing Clock preemption and loopback latency verification.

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

Hardware-verified (loopback tests passing with zero RX/RT overruns) on the
following boards:

* ``frdm_mcxc242``
* ``frdm_mcxc444``
* ``frdm_mcxe31b``
* ``frdm_mcxn947/mcxn947/cpu0``
* ``frdm_rw612``

Real-Time Preemption Results (Test 5)
-------------------------------------

Because ``midi_uart`` routes System Real-Time bytes (``0xF8`` to ``0xFF``)
through a dedicated priority ring buffer (``tx_rt_ringbuf``) and feeds the
UART TX FIFO one byte per transmit interrupt, Timing Clock bytes preempt
queued multi-byte traffic at the next byte boundary rather than waiting behind
the normal 128-byte TX ring buffer (~41 ms at 31250 baud).

Measured on ``frdm_mcxc444`` (48 MHz Cortex-M0+) during a sustained 512-byte
SysEx transfer (100% wire saturation, 57 ``-ENOBUFS`` backpressure retries,
0 RX/RT overruns):

* **SysEx payload verified**: 512 / 512 bytes bit-exact
* **ISR-generated ``0xF8`` clocks**: 12 / 12 received
* **Measured ``0xF8`` loopback latency**: ``712`` to ``1065 us`` (2 to 3 byte
  times at 320 us/byte, including UART TX/RX shifting and RX thread wake-up)
