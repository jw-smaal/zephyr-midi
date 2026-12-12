.. _chord_display_sample:

MIDI Chord Display
##################

Overview
********

This sample demonstrates a thread-safe Zephyr application that detects MIDI chords in real-time and displays them on an LVGL-powered LCD screen. The application leverages the ``midi1_harmonic`` library to analyze incoming MIDI Note messages and determine the current chord, handling complex chords and inversions.

Hardware Requirements
*********************

To run this application, the following hardware is required:

* **NXP FRDM-RW612** development board (``frdm_rw612``).
* **LCD PAR S035 SPI** Shield (or a compatible LVGL-supported SPI display).
* A **MIDI 1.0 Serial interface** (UART) connected to the board to receive MIDI data.
* A MIDI controller or sequencer sending Note messages.

Software Dependencies
*********************

This application depends on the following modules and libraries:

* **midi_uart** (``zephyr,midi-uart``) and **midi_msg**: Required for MIDI 1.0 UART reception and UMP message dispatch.
* **Zephyr OS**: For RTOS features, threading, and hardware abstraction.
* **LVGL**: For rendering the graphical user interface.

Functional Description
**********************

The application initialises the display using the LVGL library and creates a dedicated thread (``lvgl_thread``) to manage UI updates safely. As MIDI Note On and Note Off messages arrive via the ``midi_uart`` driver and ``midi_msg`` dispatcher, they are analysed by the chord and scale detection logic.

When the active notes change, the application updates a shared state and signals the display thread to render the new chord name prominently on the screen. The text is configured to wrap across multiple lines and center automatically to accommodate long chord names.

Building and Running
********************

``CMakeLists.txt`` sets ``BOARD=frdm_rw612`` and ``SHIELD=lcd_par_s035_spi`` by default. With ``zephyr-midi`` in your ``west.yml`` manifest, build from this sample directory:

.. code-block:: sh

   west build -p always
   west flash
