BBC micro:bit v2 BLE-MIDI Motion Controller Sample
#################################################

Overview
********

Reads motion data from the BBC micro:bit v2 onboard ST LSM303AGR sensor and
transmits MIDI 1.0 controller messages over Bluetooth LE (MMA/AMEI RP-052) via
the ``midi_ble`` driver and ``BT_MIDI`` service.

Onboard Sensors
***************

The BBC micro:bit v2 onboard ST LSM303AGR is exposed as two Zephyr sensor
devices:

- ``DT_ALIAS(accel0)`` (``st,lis2dh`` / ``st,lsm303agr-accel``) — 3-axis
  accelerometer (``SENSOR_CHAN_ACCEL_XYZ``).
- ``DT_ALIAS(magn0)`` (``st,lis2mdl`` / ``st,lsm303agr-magn``) — 3-axis
  magnetometer (``SENSOR_CHAN_MAGN_XYZ``).

Both devices share ``gpio0 25`` for ``irq-gpios``. The sample configures both
drivers with trigger mode disabled (polling at 100 Hz) to avoid interrupt
contention.

Controller Mapping
******************

.. list-table::
   :header-rows: 1

   * - MIDI Message
     - Sensor Input
     - Behaviour
   * - Modulation Wheel (CC 1, 0..127)
     - ``accel0`` Y axis (pitch)
     - Flat or tilted back = 0; +60 mg to +850 mg maps to 0..127.
   * - Filter Cutoff (configurable CC, default CC 74, 0..127)
     - ``magn0`` X/Y heading (yaw)
     - Relative to initial heading at boot; +/-90 degrees maps to 0..127.
       Press button A (``sw0``) to re-zero the heading reference.

Libraries Reused
****************

- **Zephyr Sensor API** (``<zephyr/drivers/sensor.h>``):
  ``sensor_sample_fetch_chan()``, ``sensor_channel_get()``,
  ``sensor_ms2_to_mg()``, and ``sensor_value_to_float()``.
- **CMSIS-DSP** (``<arm_math.h>``, ``CONFIG_CMSIS_DSP=y``):
  ``arm_fir_init_f32()`` and ``arm_fir_f32()`` configured as a 10-tap uniform
  moving-average filter (100 ms integration window at 100 Hz). Magnetometer
  X and Y components are filtered prior to ``atan2f()`` to avoid wraparound
  discontinuities at +/-180 degrees.
- **Zephyr Math Interpolation** (``<zephyr/math/interpolation.h>``):
  ``linear_interpolate()`` for piecewise-linear scaling, clamping, and deadzone
  mapping.
- **MIDI Port Helpers** (``<zephyr/audio/midi_port.h>``):
  ``midi_port_init()`` and ``midi_port_control_change()`` over ``midi_ble`` /
  ``BT_MIDI``.
- **Zephyr State Machine Framework** (``<zephyr/smf.h>``, ``CONFIG_SMF=y``):
  ``smf_set_initial()``, ``smf_set_state()``, and ``smf_run_state()`` for the
  power-management state machine.
- **Zephyr Device Power Management** (``<zephyr/pm/device.h>``,
  ``CONFIG_PM_DEVICE=y``, ``CONFIG_PM_DEVICE_RUNTIME=y``):
  ``pm_device_action_run()`` to suspend and resume ``accel0`` and ``magn0``,
  and runtime PM to suspend ``i2c0`` (``TWIM``) between transfers.

Power Management
****************

The sample runs a three-state SMF power controller:

- **DISCONNECTED** (at boot and after BLE disconnect): both ``accel0`` and
  ``magn0`` are suspended and the main thread blocks indefinitely on a
  semaphore (no sensor polling). Advertising uses ``BT_LE_ADV_CONN_FAST_1``
  (30 to 60 ms) for 30 seconds before switching to ``BT_GAP_ADV_SLOW_INT_MIN``
  to ``BT_GAP_ADV_SLOW_INT_MAX`` (1.0 to 1.2 s).
- **ACTIVE** (connected and moving): enabled sensors run at 100 Hz with
  10 ms polling and 50 ms MIDI evaluation. Each transmitted CC message or
  button A press resets the inactivity timer.
- **IDLE** (connected with no outgoing MIDI change or button press for
  ``CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S`` seconds, default 10): ``magn0`` is
  suspended and ``accel0`` drops to 10 Hz polled every 100 ms. A deviation of
  80 mg or more on any accelerometer axis, or a button A press (which also
  re-zeroes the yaw reference), returns immediately to **ACTIVE**.

``battery.conf`` disables UART, console, and logging (preventing ``uart0`` RX
from keeping the high-frequency clock active), pins the BLE connection
interval to 15 ms (top of the RP-052 range), and sets radio TX power to
-4 dBm. ``CMakeLists.txt`` applies ``battery.conf`` by default.

Configuration
*************

Updates are evaluated every 50 ms (every 5 samples). A message is transmitted
only when connected and when the output changes by at least 2 steps, or when it
returns to an endpoint (0 or 127).

The outgoing MIDI channel (1 to 16), active controllers, and Filter Cutoff CC
number are configured in ``prj.conf``:

.. code-block:: cfg

   CONFIG_MIDI_BLE_MOTION_CHANNEL=1
   CONFIG_MIDI_BLE_MOTION_MOD_WHEEL=y
   CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF=y
   CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF_CC=24
   CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S=10

``CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF_CC`` accepts Control Change numbers ``0``
to ``119`` (Kconfig default ``74``); ``prj.conf`` sets ``24`` for the Korg
modwave. Omit it when ``CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF=n``. Set
``CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S=0`` to disable stationary idle sleep
while connected.

Either controller can be set to ``n`` to omit its sensor polling, filter state,
and MIDI output. At least one controller must remain enabled. For example, to
transmit Modulation Wheel (CC 1) only:

.. code-block:: cfg

   CONFIG_MIDI_BLE_MOTION_CHANNEL=1
   CONFIG_MIDI_BLE_MOTION_MOD_WHEEL=y
   CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF=n

Requirements
************

- BBC micro:bit v2 (``bbc_microbit_v2``).
- A BLE-MIDI Central such as macOS (Audio MIDI Setup -> Window -> Show MIDI
  Studio -> Bluetooth), iOS, or Linux BlueZ.

Building and Flashing
*********************

Run from the ``zephyr-midi`` repository directory with ``zephyr-midi`` listed
in your ``west.yml`` manifest. ``CMakeLists.txt`` applies ``battery.conf`` by
default (UART and serial logging disabled):

.. code-block:: console

   west build -b bbc_microbit_v2 -p always samples/midi_ble_microbit_motion
   west flash

To build with serial console logging enabled instead:

.. code-block:: console

   west build -b bbc_microbit_v2 -p always samples/midi_ble_microbit_motion -- -DEXTRA_CONF_FILE=""
   west flash
