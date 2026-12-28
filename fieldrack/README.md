# FieldRack

**Version 0.6.0**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

A Modbus, PROFINET and OPC simulator for the M5Stack Cardputer Zero. Connect the Zero to a PLC, an HMI, a gateway, SCADA
software or a field device, choose which side it plays, and test the other side without the real machine.

Unofficial app, not affiliated with, certified or endorsed by Schneider Electric, the Modbus Organization,
PROFIBUS & PROFINET International or the OPC Foundation. **For tests on a bench, never to control a machine people work at.**

<p>
<img src="screenshots/09-typed.png" width="320" alt="Your signals with the values you typed, live"> <img src="screenshots/03-sides.png" width="320" alt="Simulate a device, or connect to a device">
<img src="screenshots/20-device.png" width="320" alt="Everything a PROFINET device can do"> <img src="screenshots/22-service-data.png" width="320" alt="Service data of a PROFINET device">
<img src="screenshots/12-browse.png" width="320" alt="Choosing signals on an OPC UA server"> <img src="screenshots/04-configuration.png" width="320" alt="A configuration">
<img src="screenshots/27-opc-da.png" width="320" alt="Values of an OPC DA server"> <img src="screenshots/25-alarms.png" width="320" alt="Alarms and events of an OPC AE server">
</p>

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/fieldrack.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/938903922da1415a30420bc780abc2344659114f/dist/fieldrack_0.6.0_arm64.deb && sudo apt install -y /tmp/fieldrack.deb
```

The same command updates an older version.

## Which side the Zero plays

A new configuration asks two things: the protocol, and the side.

| Protocol | Simulate a device (others read the Zero) | Connect to a device (the Zero reads it) |
|---|---|---|
| Modbus TCP, Ethernet | IP address, port, unit ID, answer delay. Also called server or slave | the device's address, unit ID, poll time. Also called client or master |
| Modbus RTU, USB to RS-485 | ID, baud rate, parity, stop bits. Also called slave | the same. Also called master |
| PROFINET, Ethernet | the device's IP address and station name. Also called IO device | the controller's IP address, name and update time. The device comes from a search. Also called IO controller |
| OPC UA, Ethernet | IP address, port, encryption, user name and password. Also called server | the server's address, encryption, user name and password. "Browse" picks the signals. Also called client |
| OPC DA, Ethernet | IP address, Windows user and password. Also called server | the computer's address, Windows user and password, the OPC server from a list. Also called client |
| OPC AE, Ethernet | not possible | the same, and the lowest severity to show. Also called client |

- **Signals** are yours: a name, an address, a type (BOOL to FLOAT64) and a value. Unit, scale and byte order are
  optional. A signal keeps the value you type until you change it or the other side writes to it, also after a
  restart. Only if you choose so, it moves by itself (ramp, sine, square, random, counter). CSV import and export.
- **While it runs** you can still type values and add, edit or delete signals. `Tab` shows the log and statistics.
  `T` simulates a fault: no answer, busy, device failure, inputs marked as bad, a station problem, a drop-out.
- **Searches**: PROFINET devices on the network, and Modbus unit IDs on a line.
- Modbus functions 1 to 6, 15, 16, 22, 23 and 43/14 (device identification).

## Writing to real equipment

When it connects to a device, FieldRack only reads until you press `W` and confirm. A PROFINET controller's
outputs go off again when the connection is lost. FieldRack also asks before it takes control of a PROFINET device,
before it changes a device's name, IP address, tag or location, or resets it, and before it acknowledges an alarm.

## PROFINET devices on the network

"Find PROFINET devices" lists what answers on the Ethernet port, and shows the port's name. It never searches the Wi-Fi, also when
both are connected. Press Enter on one for its page:

- **All service data**: order number, serial number, versions, tag and location, modules, diagnosis, ports, neighbours
  and logbook on one page. "Save the service data" writes it to a text file. The same parts have pages of their own,
  and "Read one record" shows any record by its number.
- **GSDML file**: FieldRack looks for the file of this device on the Zero and on USB drives, then on the device's own
  web page. Most devices do not hold their file, so it usually has to come from the maker's website.
- **Control it with FieldRack** makes a configuration that controls this device.
- **Make a copy** makes a configuration in which the Zero acts as this device, see below.
- **Change it**: flash the LED, station name, IP address, tag, location, installation date and description, and reset to
  factory settings. Each change asks first.

Reading needs an IP address in the device's network. If the Zero has none, FieldRack finds a free one, asks, and
removes it when you leave the page. Reading works while a PLC controls the device. How much a device tells depends on
the device.

## OPC UA

- **Server**: the signals are in the folder "Signals", with the node ID `ns=1;s=<name>` unless you type another one.
  Clients read, subscribe and, where you allow it, write. With "Encryption" on, it refuses connections in the
  clear.
- **Client**: type the address, open "Browse" and press Enter on the values you want. With
  "Encryption" on, it signs and encrypts. The certificate is made on first use and kept in `~/FieldRack/opcua`; some servers want you
  to trust it there first.
- Data access only: no historical data, alarms, methods or certificate sign-in. The server's certificate is not
  checked, so use it on a bench network. A password is stored readable in the configuration file, which only your user
  can open.

## Classic OPC: DA and AE

The older OPC of Windows programs, on top of Windows' own DCOM. FieldRack follows the standards OPC Data Access 2.05a and
OPC Alarms and Events 1.10, so it is not made for one maker's product.

- **Connect to an OPC DA server** on a Windows computer: type the computer's address and a Windows user in Settings.
  "Server" then lists the OPC servers it has; pick one, and browse its values. Works with servers of version 1.0,
  2.0 and 3.0 that offer synchronous reading, which nearly all do.
- **Connect to an OPC AE server**: alarms and events come in live, each alarm once and as it is now. `A` acknowledges
  one, after asking. The server calls the Zero back, so it has to run as the same Windows user, or without signed calls.
- **Simulate an OPC DA server**: Windows programs find it as `FieldRack.Simulator.1`, by the Zero's IP address. The
  program has to run as a Windows user with the same name and password as in Settings. Some programs want the server
  to be known on their own computer first; its class ID is `{8E4C51B6-3F0D-4B7E-9C1A-46524B530401}`. Clients that
  only know the calls back of version 1.0 (IDataObject) get no changes by themselves; reading works.
- On the Windows computer, allow the user under "Component Services > DCOM Config" (remote launch, activation and access),
  and TCP port 135 and the program itself in the firewall. FieldRack uses TCP ports 135 and 49320.
- Signing in is with NTLM version 2, all of FieldRack's calls are signed, and passwords are never sent. Domain users:
  `DOMAIN\name`. Kerberos is not supported.

## PROFINET simulation

The only IP address you type is the Zero's own: the device's when it simulates a device, the controller's when it
controls one. FieldRack adds it to the Ethernet port while the configuration runs, and says so if another device on the
cable already has it.

- **Device**: it starts as `fieldrack` with 192.168.0.20. "Device > GSDML file for the PLC" writes the file to `~/FieldRack` or a USB drive.
  Import it in the controller's software, plug the modules, and use the same station name there. The slots follow the
  controller's configuration. A controller may set another IP address. Leave the address empty to start without one.
- **Controller**: copy the device's GSDML file to `~/FieldRack` or a USB drive and press Start. FieldRack searches the
  cable; pick the device. It then finds the GSDML file, reads the modules and makes the signals. If the device has no
  modules yet, choose them on the page that opens. Press Start again to connect.
- The device keeps its IP address when it is in the controller's network. If the device is in another network,
  FieldRack offers a free address there for the controller. If it has no address, FieldRack gives it one.
- **Copy of another device**: the Zero takes the station name, IP address, vendor and device IDs, order number and modules
  of a device, so a controller connects to it with the project made for the original. Choose "Make a copy" on the page
  of a device, or in a PROFINET device configuration "Device", which can also copy from a GSDML file alone. The inputs
  start with the values the original has, if it tells them. The copy needs the original's GSDML file, exchanges the
  cyclic data and accepts the start-up parameters, but it does not do what the original does with them. It does not
  copy the serial number, diagnosis or maker's own records. Unplug the original before you start the copy; Start refuses while its
  IP address is still on the cable.
- Conformance class A, real-time class 1 (RT). The update time is 1 to 512 ms; the Details page shows how many frames
  were late and by how much. Not supported: IRT, PROFIsafe, MRP, shared device, optional pluggable submodules, more than
  one device per controller.
- FieldRack's own device uses the development vendor ID 0xFFFF, which PI has not assigned to anyone. It is not certified.

## Tests

Tested against [p-net](https://github.com/rtlabs-com/p-net) as a device, a Python controller,
[pymodbus](https://github.com/pymodbus-dev/pymodbus) and [asyncua](https://github.com/FreeOpcUa/opcua-asyncio),
the DCOM client of [impacket](https://github.com/fortra/impacket) and an own AE test server, with frames recorded from a real S7-1500 in the unit tests.
Not tested on a real PLC, with a commercial OPC UA product, or with a Windows OPC DA or AE server yet.

## Keys

| Where | Key | Does |
|---|---|---|
| Anywhere | arrows or F X Z C, Enter, Esc | move, open, back |
| Start | N, P, H | new configuration, PROFINET devices, help |
| Signals | digits, Enter | type a value, or switch a bit (1 and 0 work too) |
| Typing a value | Enter, Tab, Esc | save, save and go to the next one, cancel |
| Signals | N, E, D | new, edit, delete |
| Signals | T, W | simulate a fault, switch writing |
| Signals | M | copy, hold all values, CSV import and export |
| Signals | Tab | signals, log, details (while it runs) |
| Modules | Enter, A | change the slot, create signals |
| Events | Enter, A, Tab | show all of it, acknowledge an alarm, log and details |
| Browse | Enter, A | open a folder, add or remove a value, add all values here |

Configurations are JSON files in `~/FieldRack/configs`.

## Network and permissions

The app adds its IP address next to the ones the port has and removes it when it stops, so other connections keep
working. The package gives its own binary `cap_net_raw`, `cap_net_admin`, `cap_net_bind_service` and `cap_sys_nice`
(PROFINET frames, own address, ports 135 and 502, real-time priority), so it does not run as root.

## Build

    # simulator (SDL) and unit tests
    cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/fieldrack_tests

    scripts/build-deb.sh                # device .deb -> dist/fieldrack_<version>_arm64.deb
    sudo tools/screenshots.sh           # store screenshots, against a second FieldRack on a virtual cable
    python3 ../test-env/lint.py .       # store rules
    ../test-env/test-app.sh fieldrack   # install and run in the emulated Cardputer Zero

`build/sim/fieldrack_run <config.json>` runs a configuration without the screen.
