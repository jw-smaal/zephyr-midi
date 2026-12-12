.. _midi1_arp_phase_shift_experimental:

MIDI 1.0 Phasing Arpeggiator (Experimental)
###########################################

:Author: Jan-Willem Smaal <usenet@gispen.org>

Overview
********
This is a Phasing Arpeggiator reference application for ``zephyr-midi`` with real-time hardware controls for BPM and an OLED status display. It targets the FRDM-MCXC242 (64 KB Flash, 16 KB RAM) to demonstrate that the MIDI UART driver, MIDI clock generator, harmonic library, and user interface fit on smaller microcontrollers.

Key Features:
* **Modular Architecture:** Logic is separated into ``arp`` (sequencing), ``tempo`` (digital clock management), and ``display_mgr`` (OLED interface).
* **Rotary Encoder UI:** Precision control using a 5-pin rotary encoder:
    * **Rotation:** Adjusts the active parameter (indicated by a ``*``).
    * **Click (D2):** Cycles focus between **BPM**, **Drift**, and **Mode**.
    * **Pending Mode Selection:** When adjusting the Arpeggiator Mode, the change is only applied after clicking the encoder button (a ``?`` indicates confirmation is needed).
* **Precision BPM Control:** 
    * **Coarse:** Adjust BPM in **1.00** increments by turning the knob.
    * **Fine (SHIFT):** Hold **D10** while turning to adjust in **0.01** increments.


* **OLED Dashboard:** Real-time visualization on an **SSD1306** display, showing:

    * Arpeggiator Mode and Latch status.
    * High-precision BPM readout.
    * Phase Drift Cycle value.
    * Active note count.
* **Rhythmic Phasing & Process Modes:** 
    * Slow drift logic for minimalist textures.
    * Additive/Subtractive sequence evolution.

Hardware Configuration
**********************
* **FRDM-MCXC242:** 
    * **Encoder Phase A:** Pin **D6**.
    * **Encoder Phase B:** Pin **D7**.
    * **Encoder Button:** Pin **D2**.
    * **Button D10:** SHIFT (Fine BPM Adjustment).
    * **Button SW2:** Latch Toggle.
    * **Button SW3:** Clear Arpeggiator.

    * **OLED (SSD1306):** Standard Arduino Header I2C pins.

Requirements
************
* FRDM-MCXC242 with UART configured for MIDI (mikroBUS LPUART1), a hardware counter (PIT0), a rotary encoder, tactile buttons, and an SSD1306 I2C display.

Building and Running
********************
``frdm_mcxc242`` is configured as the default board in ``CMakeLists.txt``:

.. code-block:: bash

   west build -p always samples/midi1_arp_phase_shift

Once flashed, use the rotary encoder to adjust the BPM and watch the OLED display update in real time. Use SW2, SW3, and the D10 SHIFT button to explore the phasing and additive musical patterns.



