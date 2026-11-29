package com.burhan.engine.settings

import android.content.Context
import com.burhan.engine.ai.AiAgentConfig
import com.burhan.engine.ai.AiProvider

/**
 * Non-secret AI configuration plus the permission mode.
 *
 * The API key itself lives in [SecretStore]; only its presence is recorded here so the UI can
 * show "key set" without ever reading the value.
 */
class AiSettings(context: Context) {

    private val preferences = context.getSharedPreferences("burhan.ai", Context.MODE_PRIVATE)
    private val secrets = SecretStore(context)

    var provider: AiProvider
        get() = runCatching {
            AiProvider.valueOf(preferences.getString("provider", AiProvider.OpenAI.name)!!)
        }.getOrDefault(AiProvider.OpenAI)
        set(value) = preferences.edit().putString("provider", value.name).apply()

    var endpoint: String
        get() = preferences.getString("endpoint", "") ?: ""
        set(value) = preferences.edit().putString("endpoint", value).apply()

    var model: String
        get() = preferences.getString("model", "") ?: ""
        set(value) = preferences.edit().putString("model", value).apply()

    /** Permission mode id used by the native tool registry. */
    var permissionMode: String
        get() = preferences.getString("mode", "assisted") ?: "assisted"
        set(value) = preferences.edit().putString("mode", value).apply()

    fun hasApiKey(): Boolean = secrets.exists(SecretStore.AI_API_KEY)

    fun saveApiKey(key: String): Boolean = secrets.put(SecretStore.AI_API_KEY, key.trim())

    fun clearApiKey() {
        secrets.delete(SecretStore.AI_API_KEY)
    }

    /** Builds the agent configuration; returns null when no key is stored. */
    fun toAgentConfig(): AiAgentConfig? {
        val key = secrets.get(SecretStore.AI_API_KEY)
        if (key.isNullOrBlank()) return null
        val chosen = provider
        val resolvedEndpoint = endpoint.ifBlank { chosen.defaultEndpoint }
        val resolvedModel = model.ifBlank { chosen.defaultModel }
        if (resolvedEndpoint.isBlank() || resolvedModel.isBlank()) return null
        return AiAgentConfig(
            provider = chosen,
            endpoint = resolvedEndpoint,
            model = resolvedModel,
            apiKey = key
        )
    }

    fun describe(): String {
        val chosen = provider
        val modelName = model.ifBlank { chosen.defaultModel }
        return "${chosen.label} · $modelName · ${if (hasApiKey()) "key stored" else "no key"}"
    }
}
