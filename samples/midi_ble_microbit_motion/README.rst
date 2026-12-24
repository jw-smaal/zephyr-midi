BBC micro:bit v2 BLE-MIDI Motion Controller Sample
#################################################

Overview
********

Reads Y-axis tilt from the BBC micro:bit v2 onboard ST LSM303AGR accelerometer
and transmits a single configurable MIDI 1.0 Control Change message (7-bit by
default, or optional 14-bit MSB/LSB pair) over Bluetooth LE (MMA/AMEI RP-052)
via the ``midi_ble`` driver and ``BT_MIDI`` service.

Onboard Sensor
**************

The sample uses ``DT_ALIAS(accel0)`` (``st,lis2dh`` / ``st,lsm303agr-accel``)
in polling mode (``CONFIG_LIS2DH_TRIGGER_NONE=y``). The onboard magnetometer
(``st,lis2mdl``) is not used and is disabled in ``prj.conf`` via
``CONFIG_LIS2MDL=n`` to reduce power consumption.

Controller Mapping
******************

.. list-table::
   :header-rows: 1

   * - Mode
     - Sensor Input
     - Behaviour
   * - 7-bit CC (default, 0..127)
     - ``accel0`` Y axis (bipolar tilt)
     - -850 mg maps to 0; +/-60 mg deadzone centred at 64; +850 mg maps to 127.
   * - 14-bit CC (MSB + LSB, 0..16383)
     - ``accel0`` Y axis (bipolar tilt)
     - -850 mg maps to 0; +/-60 mg deadzone centred at 8192; +850 mg maps to
       16383. Sent on ``CC`` (0..31) followed by ``CC + 32`` (32..63).

Libraries Reused
****************

- **Zephyr Sensor API** (``<zephyr/drivers/sensor.h>``):
  ``sensor_sample_fetch_chan()``, ``sensor_channel_get()``,
  ``sensor_attr_set()``, ``sensor_ms2_to_ug()``, and ``sensor_ms2_to_mg()``.
- **CMSIS-DSP** (``<arm_math.h>``, ``CONFIG_CMSIS_DSP=y``):
  ``arm_fir_init_f32()`` and ``arm_fir_f32()`` configured as a 10-tap uniform
  moving-average filter (100 ms integration window at 100 Hz).
- **Zephyr Math Interpolation** (``<zephyr/math/interpolation.h>``):
  ``linear_interpolate()`` for piecewise-linear scaling, clamping, and deadzone
  mapping.
- **MIDI Port Helpers** (``<zephyr/audio/midi_port.h>``):
  ``midi_port_init()``, ``midi_port_control_change()``, and
  ``midi_port_control_change_14bit()`` over ``midi_ble`` / ``BT_MIDI``.
- **Zephyr State Machine Framework** (``<zephyr/smf.h>``, ``CONFIG_SMF=y``):
  ``smf_set_initial()``, ``smf_set_state()``, and ``smf_run_state()`` for the
  power-management state machine.
- **Zephyr Device Power Management** (``<zephyr/pm/device.h>``,
  ``CONFIG_PM_DEVICE=y``, ``CONFIG_PM_DEVICE_RUNTIME=y``):
  ``pm_device_action_run()`` to suspend and resume ``accel0``, and runtime PM
  to suspend ``i2c0`` (``TWIM``) between transfers.

Power Management
****************

The sample runs a three-state SMF power controller:

- **DISCONNECTED** (at boot and after BLE disconnect): ``accel0`` is suspended
  and the main thread blocks indefinitely on a semaphore (no sensor polling).
  Advertising uses ``BT_LE_ADV_CONN_FAST_1`` (30 to 60 ms) for 30 seconds
  before switching to ``BT_GAP_ADV_SLOW_INT_MIN`` to
  ``BT_GAP_ADV_SLOW_INT_MAX`` (1.0 to 1.2 s).
- **ACTIVE** (connected and moving): ``accel0`` runs at 100 Hz with 10 ms
  polling and 50 ms MIDI evaluation. Each transmitted CC message resets the
  inactivity timer.
- **IDLE** (connected with no outgoing MIDI change for
  ``CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S`` seconds, default 10): ``accel0``
  drops to 10 Hz polled every 100 ms. A deviation of 80 mg or more on any
  accelerometer axis returns immediately to **ACTIVE**.

``battery.conf`` disables UART, console, and logging (preventing ``uart0`` RX
from keeping the high-frequency clock active), pins the BLE connection
interval to 15 ms (top of the RP-052 range), and sets radio TX power to
-4 dBm. ``CMakeLists.txt`` applies ``battery.conf`` by default.

Configuration
*************

Updates are evaluated every 50 ms (every 5 samples). A message is transmitted
only when connected and when the output changes by at least 2 steps (7-bit) or
64 counts (14-bit), or when it reaches an endpoint (0, maximum) or the centre
(64 or 8192).

The outgoing MIDI channel (1 to 16), controller number, 7-bit/14-bit mode, and
idle timeout are configured in ``prj.conf``:

.. code-block:: cfg

   CONFIG_MIDI_BLE_MOTION_CHANNEL=1
   CONFIG_MIDI_BLE_MOTION_CC=1
   CONFIG_MIDI_BLE_MOTION_14BIT_CC=n
   CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S=10

``CONFIG_MIDI_BLE_MOTION_CC`` accepts Control Change numbers ``0`` to ``119``
(default ``1`` for Modulation Wheel; for example, ``24`` for Filter Cutoff on
the Korg modwave). When ``CONFIG_MIDI_BLE_MOTION_14BIT_CC=y``, the controller
number must be in the range ``0`` to ``31`` (enforced by a build assertion).
Set ``CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S=0`` to disable stationary idle
sleep while connected.

For example, to transmit 14-bit Modulation Wheel (CC 1 MSB + CC 33 LSB):

.. code-block:: cfg

   CONFIG_MIDI_BLE_MOTION_CHANNEL=1
   CONFIG_MIDI_BLE_MOTION_CC=1
   CONFIG_MIDI_BLE_MOTION_14BIT_CC=y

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
