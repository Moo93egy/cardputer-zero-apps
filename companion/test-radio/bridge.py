#!/usr/bin/env python3
"""A Bluetooth controller for the kernel (through /dev/vhci) and a virtual phone next to it.

Everyone who connects to TCP port 9637 gets a Bluetooth LE connection to the device whose id
ends in argv[1], made by the virtual phone. Whole messages with a 4-byte length go in and out, so a
client for the Wi-Fi transport of PROTOCOL.md can also test the Bluetooth one.
"""
import asyncio
import logging
import struct
import sys

from bumble.controller import Controller
from bumble.core import UUID, AdvertisingData
from bumble.device import Device, Peer
from bumble.hci import Address
from bumble.host import Host
from bumble.link import LocalLink
from bumble.transport import open_transport

SERVICE = UUID("7a65726f-6c69-4e6b-8001-00805f9b34fb")
RX = UUID("7a65726f-6c69-4e6b-8002-00805f9b34fb")
TX = UUID("7a65726f-6c69-4e6b-8003-00805f9b34fb")


async def find(phone, device):
    found = asyncio.get_running_loop().create_future()

    def seen(adv):
        print("seen", adv.address, adv.data, flush=True)
        if adv.data.get(AdvertisingData.MANUFACTURER_SPECIFIC_DATA) == (0xFFFF, bytes.fromhex(device)) and not found.done():
            found.set_result(adv.address)

    phone.on("advertisement", seen)
    await phone.start_scanning(active=True)
    try:
        return await asyncio.wait_for(found, 20)
    finally:
        await phone.stop_scanning()
        phone.remove_listener("advertisement", seen)


async def serve(phone, device, reader, writer):
    connection = None
    try:
        connection = await phone.connect(await find(phone, device))
        peer = Peer(connection)
        mtu = await peer.request_mtu(247)
        service = (await peer.discover_service(SERVICE))[0]
        await service.discover_characteristics()
        rx, tx = service.get_characteristics_by_uuid(RX)[0], service.get_characteristics_by_uuid(TX)[0]
        await tx.discover_descriptors()
        message = bytearray()

        def arrived(value):
            message.extend(value[1:])
            if value[0]:
                writer.write(struct.pack(">I", len(message)) + message)
                message.clear()

        await tx.subscribe(arrived)
        print(f"connected, MTU {mtu}", flush=True)
        connection.on("disconnection", lambda _: writer.close())
        while True:
            size, = struct.unpack(">I", await reader.readexactly(4))
            data = await reader.readexactly(size)
            step = mtu - 4
            for i in range(0, size, step):
                await rx.write_value(bytes([i + step >= size]) + data[i:i + step], with_response=True)
    except asyncio.IncompleteReadError:
        pass
    except Exception:
        logging.exception("bridge")
    finally:
        writer.close()
        if connection:
            try:
                await connection.disconnect()
            except Exception as e:
                print("disconnect:", e, flush=True)


async def main():
    async with await open_transport("vhci") as hci:
        link = LocalLink()
        zero = Controller("zero", hci.source, hci.sink, link, "F0:F1:F2:F3:F4:F5/P")
        # The simulated link names the sender by its random address, but BlueZ uses the public one.
        zero.random_address = zero.public_address
        host = Host()
        host.controller = Controller("phone", link=link, public_address="C0:C1:C2:C3:C4:C5/P")
        phone = Device(name="phone", address=Address("E0:E1:E2:E3:E4:E5"), host=host)
        await phone.power_on()
        await asyncio.start_server(lambda r, w: serve(phone, sys.argv[1], r, w), "127.0.0.1", 9637)
        print("ready", flush=True)
        await asyncio.Event().wait()


logging.basicConfig(level="WARNING")
asyncio.run(main())
