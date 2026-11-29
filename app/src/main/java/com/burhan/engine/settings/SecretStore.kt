package com.burhan.engine.settings

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import android.util.Log
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * Secret storage for AI provider keys.
 *
 * Keys are encrypted with a non-exportable AES-256-GCM key held by the Android Keystore, so
 * neither the APK, a backup, nor a root-level file copy of the app data yields a usable key.
 * Nothing is ever written to logs, and [delete] removes the stored ciphertext immediately.
 */
class SecretStore(context: Context) {

    private val preferences =
        context.getSharedPreferences("burhan.secrets", Context.MODE_PRIVATE)

    /** Stores or replaces a secret. Returns false when the Keystore is unavailable. */
    fun put(name: String, value: String): Boolean {
        if (value.isEmpty()) {
            delete(name)
            return true
        }
        return try {
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.ENCRYPT_MODE, secretKey())
            val ciphertext = cipher.doFinal(value.toByteArray(Charsets.UTF_8))
            val payload = Base64.encodeToString(cipher.iv, Base64.NO_WRAP) + ":" +
                Base64.encodeToString(ciphertext, Base64.NO_WRAP)
            preferences.edit().putString(name, payload).apply()
            true
        } catch (error: Exception) {
            Log.e(TAG, "cannot store secret $name", error)
            false
        }
    }

    /** Returns the plaintext secret, or null when absent or undecryptable. */
    fun get(name: String): String? {
        val payload = preferences.getString(name, null) ?: return null
        val parts = payload.split(':')
        if (parts.size != 2) return null
        return try {
            val iv = Base64.decode(parts[0], Base64.NO_WRAP)
            val data = Base64.decode(parts[1], Base64.NO_WRAP)
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.DECRYPT_MODE, secretKey(), GCMParameterSpec(128, iv))
            String(cipher.doFinal(data), Charsets.UTF_8)
        } catch (error: Exception) {
            Log.e(TAG, "cannot read secret $name", error)
            null
        }
    }

    fun exists(name: String): Boolean = preferences.contains(name)

    /** Removes the ciphertext and, when no secret remains, the Keystore entry itself. */
    fun delete(name: String) {
        preferences.edit().remove(name).apply()
        if (preferences.all.isEmpty()) {
            try {
                keyStore().deleteEntry(KEY_ALIAS)
            } catch (error: Exception) {
                Log.w(TAG, "cannot delete keystore entry", error)
            }
        }
    }

    private fun secretKey(): SecretKey {
        val store = keyStore()
        (store.getEntry(KEY_ALIAS, null) as? KeyStore.SecretKeyEntry)?.let { return it.secretKey }
        val generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE)
        generator.init(
            KeyGenParameterSpec.Builder(
                KEY_ALIAS,
                KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
            )
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                // No user-authentication binding: the engine also calls the provider from a
                // background agent loop. The key still cannot leave the Keystore.
                .setRandomizedEncryptionRequired(true)
                .build()
        )
        return generator.generateKey()
    }

    private fun keyStore(): KeyStore =
        KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }

    companion object {
        private const val TAG = "SecretStore"
        private const val KEY_ALIAS = "burhan_ai_provider_key"
        private const val ANDROID_KEYSTORE = "AndroidKeyStore"
        private const val TRANSFORMATION = "AES/GCM/NoPadding"

        /** SharedPreferences key for the active provider's key. */
        const val AI_API_KEY = "ai.api.key"
    }
}
