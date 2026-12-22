package zerolink.app

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.ParcelUuid
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import zerolink.core.Fragments
import zerolink.core.Transport
import java.io.IOException
import java.util.UUID
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

private val SERVICE = UUID.fromString("7a65726f-6c69-4e6b-8001-00805f9b34fb")
private val RX = UUID.fromString("7a65726f-6c69-4e6b-8002-00805f9b34fb")
private val TX = UUID.fromString("7a65726f-6c69-4e6b-8003-00805f9b34fb")
private val CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

fun bluetoothOn(context: Context) = context.getSystemService(BluetoothManager::class.java)?.adapter?.isEnabled == true

/** Finds the device with this [id] and connects to it. The caller has checked the permissions. */
@SuppressLint("MissingPermission")
suspend fun openBluetooth(context: Context, id: String): BleTransport {
    val tail = id.takeLast(8).chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter
    if (adapter == null || !adapter.isEnabled) throw UserException(R.string.error_bluetooth_off)
    val scanner = adapter.bluetoothLeScanner ?: throw UserException(R.string.error_bluetooth_off)
    val found = withTimeoutOrNull(12_000) {
        callbackFlow {
            val callback = object : ScanCallback() {
                override fun onScanResult(type: Int, result: ScanResult) {
                    if (tail.contentEquals(result.scanRecord?.getManufacturerSpecificData(0xFFFF))) trySend(result.device)
                }

                override fun onScanFailed(code: Int) {
                    close(IOException("Bluetooth scan failed ($code)"))
                }
            }
            scanner.startScan(
                listOf(ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()),
                ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(),
                callback,
            )
            awaitClose { if (adapter.isEnabled) scanner.stopScan(callback) }
        }.first()
    } ?: throw UserException(R.string.error_not_nearby)
    return withContext(Dispatchers.IO) {
        try {
            BleTransport(context, found)
        } catch (e: CancellationException) {
            throw e
        } catch (_: IOException) { // Android's first try often fails for no reason (status 133)
            Thread.sleep(600)
            BleTransport(context, found)
        }
    }
}

/** Whole messages over the GATT service of PROTOCOL.md. The constructor connects and blocks. */
@SuppressLint("MissingPermission")
class BleTransport(context: Context, device: BluetoothDevice) : Transport {
    override val kind = Transport.Kind.Bluetooth

    private enum class Step { Connected, Mtu, Services, Subscribed, Written }

    private val steps = LinkedBlockingQueue<Pair<Step?, Int>>()
    private val inbox = LinkedBlockingQueue<ByteArray>() // an empty array says: closed
    private val joiner = Fragments.Joiner()

    @Volatile private var closed = false

    @Volatile private var mtu = 23

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, state: Int) {
            if (state == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                steps.add(Step.Connected to status)
            } else if (state == BluetoothProfile.STATE_DISCONNECTED) {
                ended()
                gatt.close()
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, value: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) mtu = value
            steps.add(Step.Mtu to BluetoothGatt.GATT_SUCCESS) // a small MTU works too
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            steps.add(Step.Services to status)
        }

        override fun onDescriptorWrite(gatt: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            steps.add(Step.Subscribed to status)
        }

        override fun onCharacteristicWrite(gatt: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            steps.add(Step.Written to status)
        }

        override fun onCharacteristicChanged(gatt: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) = arrived(value)

        @Deprecated("Android 12 and older")
        @Suppress("DEPRECATION")
        override fun onCharacteristicChanged(gatt: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) arrived(c.value)
        }
    }

    private val gatt: BluetoothGatt = device.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE)
        ?: throw IOException("Bluetooth is not ready.")
    private val rx: BluetoothGattCharacteristic

    init {
        try {
            await(Step.Connected, 15)
            if (gatt.requestMtu(517)) await(Step.Mtu, 10)
            if (!gatt.discoverServices()) throw IOException("Bluetooth is busy.")
            await(Step.Services, 15)
            val service = gatt.getService(SERVICE) ?: throw IOException("The device does not offer ZeroLink.")
            rx = service.getCharacteristic(RX)
            val tx = service.getCharacteristic(TX)
            gatt.setCharacteristicNotification(tx, true)
            subscribe(tx.getDescriptor(CCCD))
            await(Step.Subscribed, 10)
            gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
        } catch (e: Exception) {
            close()
            throw e as? IOException ?: IOException("Bluetooth failed.", e)
        }
    }

    @Suppress("DEPRECATION")
    private fun subscribe(d: BluetoothGattDescriptor) {
        val value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        val ok = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeDescriptor(d, value) == BluetoothStatusCodes.SUCCESS
        } else {
            d.value = value
            gatt.writeDescriptor(d)
        }
        if (!ok) throw IOException("Bluetooth is busy.")
    }

    private fun arrived(value: ByteArray) {
        try {
            joiner.add(value)?.let { if (it.isNotEmpty()) inbox.add(it) }
        } catch (_: IOException) {
            close()
        }
    }

    private fun ended() {
        closed = true
        steps.add(null to 0)
        inbox.add(ByteArray(0))
    }

    private fun await(step: Step, seconds: Long) {
        while (true) {
            val (got, status) = steps.poll(seconds, TimeUnit.SECONDS) ?: throw IOException("Bluetooth did not answer in time.")
            if (got == null) throw IOException("The Bluetooth connection ended.")
            if (got != step) continue
            if (status != BluetoothGatt.GATT_SUCCESS) throw IOException("Bluetooth failed ($status).")
            return
        }
    }

    override fun read(): ByteArray {
        // The device answers a status request every few seconds, so this long a silence means it is gone.
        val m = inbox.poll(45, TimeUnit.SECONDS) ?: throw IOException("The device did not answer in time.")
        if (m.isEmpty()) {
            inbox.add(m)
            throw IOException("The Bluetooth connection ended.")
        }
        return m
    }

    @Suppress("DEPRECATION")
    override fun write(message: ByteArray) {
        for (part in Fragments.split(message, minOf(mtu - 3, 509))) {
            if (closed) throw IOException("The Bluetooth connection ended.")
            val ok = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                gatt.writeCharacteristic(rx, part, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
            } else {
                rx.value = part
                gatt.writeCharacteristic(rx)
            }
            if (!ok) throw IOException("Bluetooth is busy.")
            await(Step.Written, 10)
        }
    }

    override fun close() {
        if (closed) return
        ended()
        gatt.disconnect()
        gatt.close()
    }
}
