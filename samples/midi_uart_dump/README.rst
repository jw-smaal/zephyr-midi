MIDI UART Raw Dump Sample
=========================

Overview
--------

Minimal sample demonstrating the ``zephyr,midi-uart`` driver and
``<zephyr/drivers/midi.h>`` API. Each received MIDI 1.0 message (excluding
System Real-Time bytes ``0xF8`` to ``0xFF``) is printed as hexadecimal wire
bytes on the board console.

Wiring (FRDM-MCXE31B)
---------------------

* **MIDI IN (LPUART2 RX)**: Arduino header ``D0`` (``PTA8``), 31250 baud 8N1.
* **MIDI OUT (LPUART2 TX)**: Arduino header ``D1`` (``PTA9``), unused by this
  receive-only sample.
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

Hardware-verified on the following boards:

* ``frdm_mcxc242``
* ``frdm_mcxc444``
* ``frdm_mcxe31b``
* ``frdm_mcxn947/mcxn947/cpu0``
* ``frdm_rw612``
