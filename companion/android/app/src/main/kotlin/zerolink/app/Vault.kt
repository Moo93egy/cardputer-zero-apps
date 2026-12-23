package zerolink.app

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import androidx.core.content.edit
import kotlinx.serialization.Serializable
import kotlinx.serialization.encodeToString
import zerolink.core.B64
import zerolink.core.PairLink
import zerolink.core.json
import java.security.GeneralSecurityException
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/** A paired device. [key] is encrypted with a key that never leaves the phone's secure hardware. */
@Serializable
data class Device(val id: String, val name: String, val phone: String, val key: String, val host: String, val port: Int) {
    val bluetoothName get() = PairLink.bluetoothName(id)
}

/** Keeps the paired devices. */
class Vault(context: Context) {
    private val prefs = context.getSharedPreferences("devices", Context.MODE_PRIVATE)

    fun load(): List<Device> = try {
        json.decodeFromString(prefs.getString("list", null) ?: "[]")
    } catch (_: IllegalArgumentException) {
        emptyList()
    }

    fun save(list: List<Device>) = prefs.edit { putString("list", json.encodeToString(list)) }

    fun seal(plain: String): String = Cipher.getInstance(AES).run {
        init(Cipher.ENCRYPT_MODE, master())
        B64.encode(iv + doFinal(plain.encodeToByteArray()))
    }

    /** Returns null when the phone's key store lost its key. */
    fun open(sealed: String): ByteArray? = try {
        val b = B64.decode(sealed)
        Cipher.getInstance(AES).run {
            init(Cipher.DECRYPT_MODE, master(), GCMParameterSpec(128, b, 0, 12))
            B64.decode(doFinal(b, 12, b.size - 12).decodeToString())
        }
    } catch (_: GeneralSecurityException) {
        null
    }

    private fun master(): SecretKey {
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (store.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").run {
            init(
                KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .build(),
            )
            generateKey()
        }
    }

    private companion object {
        const val ALIAS = "zerolink"
        const val AES = "AES/GCM/NoPadding"
    }
}
