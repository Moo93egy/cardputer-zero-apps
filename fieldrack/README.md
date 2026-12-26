# FieldRack

**Version 0.2.0**, not in the Cardputer Zero store yet, available here now. [Install](#install)

A Modbus and PROFINET simulator for the M5Stack Cardputer Zero. Connect the Zero to a PLC, an HMI, a gateway or a
field device, choose which side it plays, and test the other side without the real machine.

Unofficial app, not affiliated with, certified or endorsed by Schneider Electric, the Modbus Organization or
PROFIBUS & PROFINET International. **For tests on a bench, never to control a machine people work at.**

<p>
<img src="screenshots/08-typed.png" width="320" alt="Your signals with the values you typed, live"> <img src="screenshots/07-typing.png" width="320" alt="Typing a value while the simulation runs">
<img src="screenshots/05-signal.png" width="320" alt="Editing a signal"> <img src="screenshots/03-configuration.png" width="320" alt="A configuration">
<img src="screenshots/12-profinet-controller.png" width="320" alt="A PROFINET controller reading a device"> <img src="screenshots/01-start.png" width="320" alt="Saved configurations">
</p>

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/fieldrack.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/40af6ac7edb0e09cac84988d503551a6b3c19dc7/dist/fieldrack_0.2.0_arm64.deb && sudo apt install -y /tmp/fieldrack.deb
```

The same command updates an older version.

## Roles

| Role | Connection | What you set |
|---|---|---|
| Modbus TCP server (slave) | Ethernet | IP address, port, unit ID, signals, answer delay |
| Modbus TCP client (master) | Ethernet | the server's address, unit ID, signals, poll time |
| Modbus RTU slave / master | USB to RS-485 adapter | ID, baud rate, parity, stop bits, signals |
| PROFINET IO device | Ethernet | station name, IP address (or given by the PLC), signals |
| PROFINET IO controller | Ethernet | the device's name and IP address, GSDML file, modules, update time |

- **Signals** are yours: a name, an address, a type (BOOL to FLOAT64) and a value. Unit, scale and byte order are
  optional. A signal keeps the value you type until you change it or the other side writes to it, also after a
  restart. Only if you choose so, it moves by itself (ramp, sine, square, random, counter). CSV import and export.
- **While it runs** you can still type values and add, edit or delete signals. `Tab` shows the log and statistics.
  `T` simulates a fault: no answer, busy, device failure, inputs marked as bad, a station problem, a drop-out.
- **Searches**: PROFINET stations on the network (with name and IP address setting), and Modbus unit IDs on a line.
- Modbus functions 1 to 6, 15, 16, 22, 23 and 43/14 (device identification).

## Writing to real equipment

As a client, master or controller, FieldRack only reads until you press `W` and confirm. A PROFINET controller's
outputs go off again when the connection is lost. FieldRack also asks before it takes control of a PROFINET device,
and before it changes a station's name or IP address.

## PROFINET

- **Device**: "Export the GSDML file" writes it to `~/FieldRack` or a USB drive. Import it in the engineering
  software, plug the modules, and give the device its station name. The slots follow the PLC's configuration.
- **Controller**: copy the device's GSDML file to `~/FieldRack` or a USB drive, choose it under "Device", set the
  modules as they are plugged, and press `A` there to create a signal for every input and output.
- Conformance class A, real-time class 1 (RT). The update time is 1 to 512 ms; the Details page shows how many frames
  were late and by how much. Not supported: IRT, PROFIsafe, MRP, shared device, optional pluggable submodules, more than
  one device per controller.
- The device uses the development vendor ID 0xFFFF, which PI has not assigned to anyone. It is not certified.

Tested against [p-net](https://github.com/rtlabs-com/p-net) as a device, a Python controller and
[pymodbus](https://github.com/pymodbus-dev/pymodbus), with frames recorded from a real S7-1500 in the unit tests.
Not tested on a real PLC yet.

## Keys

| Where | Key | Does |
|---|---|---|
| Anywhere | arrows or F X Z C, Enter, Esc | move, open, back |
| Start | N, P, H | new configuration, PROFINET search, help |
| Signals | digits, Enter | type a value, or switch a bit (1 and 0 work too) |
| Typing a value | Enter, Tab, Esc | save, save and go to the next one, cancel |
| Signals | N, E, D | new, edit, delete |
| Signals | S, T, W | start or stop, simulate a fault, switch writing |
| Signals | M | copy, hold all values, CSV import and export |
| Signals | Tab | signals, log, details (while it runs) |
| Modules | Enter, A | change the slot, create signals |

Configurations are JSON files in `~/FieldRack/configs`.

## Network and permissions

The app adds its IP address next to the ones the port has and removes it when it stops, so other connections keep
working. The package gives its own binary `cap_net_raw`, `cap_net_admin`, `cap_net_bind_service` and `cap_sys_nice`
(PROFINET frames, own address, port 502, real-time priority), so it does not run as root.

## Build

    # simulator (SDL) and unit tests
    cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/fieldrack_tests

    scripts/build-deb.sh                # device .deb -> dist/fieldrack_<version>_arm64.deb
    sudo tools/screenshots.sh           # store screenshots, against a second FieldRack on a virtual cable
    python3 ../test-env/lint.py .       # store rules
    ../test-env/test-app.sh fieldrack   # install and run in the emulated Cardputer Zero

`build/sim/fieldrack_run <config.json>` runs a configuration without the screen.
