Hardware Support
################

:Author: Jan-Willem Smaal <usenet@gispen.org>

This directory contains the Devicetree overlay and board configuration for the FRDM-MCXC242 target used by the Phasing Arpeggiator reference application. The overlay configures the MIDI UART, hardware counter, and user interface components (rotary encoder, OLED display, and buttons).

User Interface Components
*************************

The Phasing Arpeggiator uses the following hardware controls on the FRDM-MCXC242.

Rotary Encoder & OLED
=====================

* **Rotary Encoder (GPIO-QDEC):**
    * **Phase A:** Mapped to **D6**.
    * **Phase B:** Mapped to **D7**.
    * **Function:** Adjusts BPM (Coarse/Fine), Phase Drift, or Arpeggiator Mode.
* **Encoder Button:**
    * **Pin:** Mapped to **D2**.
    * **Function:** Cycles through the parameter menu (BPM -> Drift -> Mode). Confirms pending mode changes.
* **OLED Display (SSD1306):**
    * **Interface:** I2C (Arduino Header).
    * **Function:** Provides a real-time dashboard for BPM, mode, drift, and active notes.

Tactile Buttons
===============

* **BPM SHIFT Button:**
    * **Pin:** Mapped to **D10**.
    * **Function:** Hold while turning the encoder for **Fine BPM adjustment** (0.01 BPM increments).
* **Latch Button (SW2):**
    * **Function:** Toggles Arpeggiator Latch mode.
* **Clear Button (SW3):**
    * **Function:** Clears the current arpeggio sequence.

Visual Feedback (LEDs)
======================

* **Red LED (LED0):** Illuminates when **Latch** is active.
* **Blue LED (LED2):** **Tempo Heartbeat** - flashes on every quarter note.
* **Green LED (LED1):** Flashes briefly when the arpeggio is cleared.

Supported Board
***************

+-----------------------+------------------+-----------------------------+
| Board                 | Counter Device   | MIDI UART                   |
+=======================+==================+=============================+
| **FRDM-MCXC242**      | ``PIT0_CH0``     | ``LPUART1`` (mikroBUS)      |
+-----------------------+------------------+-----------------------------+

.. note::
   The MIDI serial driver is configured for the standard MIDI baud rate (31250). Ensure your MIDI hardware interface (optocoupler/current loop) is connected to the appropriate RX/TX pins on the specified UART.
