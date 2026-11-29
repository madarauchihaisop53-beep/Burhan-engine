package com.burhan.engine.ai

import android.util.Log
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL
import kotlin.coroutines.coroutineContext

enum class AiRole { User, Assistant, System, Tool }

data class AiMessage(val role: AiRole, val text: String, val toolName: String? = null)

enum class AiProvider(val label: String, val defaultEndpoint: String, val defaultModel: String) {
    OpenAI("OpenAI", "https://api.openai.com/v1", "gpt-4o-mini"),
    Gemini("Google Gemini", "https://generativelanguage.googleapis.com", "gemini-2.0-flash"),
    Compatible("OpenAI-compatible", "", "local-model")
}

data class AiAgentConfig(
    val provider: AiProvider,
    val endpoint: String,
    val model: String,
    val apiKey: String,
    val temperature: Double = 0.4
)

data class ToolCall(val id: String, val name: String, val arguments: JSONObject)

/**
 * Provider-independent agent loop.
 *
 * The model *never* touches the engine directly. It returns structured tool calls, this loop
 * forwards each one to the native registry through the editor bridge, and the result is fed back
 * as an observation. That means every AI mutation goes through the same permission checks and
 * undo stack as a human edit, and stopping the loop is always possible.
 */
class AiAgent(
    private val config: AiAgentConfig,
    private val toolExecutor: (name: String, arguments: JSONObject, mode: String) -> JSONObject,
    private val logSink: (AiMessage) -> Unit,
    private val sceneSummary: () -> String
) {

    @Volatile
    private var cancelled = false

    fun cancel() {
        cancelled = true
    }

    /**
     * Runs one agent turn. [catalog] is the reply to the native `tools` command, so the
     * schemas the model sees are exactly the ones the registry will enforce.
     */
    suspend fun run(prompt: String, mode: String, catalog: JSONObject) = withContext(Dispatchers.IO) {
        cancelled = false
        val openAiTools = catalog.optJSONArray("openai") ?: JSONArray()
        geminiSchemas = catalog.optJSONArray("gemini")
        if (openAiTools.length() == 0) {
            logSink(AiMessage(AiRole.System, "No tool schemas available from the engine."))
            return@withContext
        }
        logSink(
            AiMessage(
                AiRole.System,
                "Using ${config.provider.label} · ${config.model} · mode $mode · ${openAiTools.length()} tools"
            )
        )

        var currentPrompt = prompt
        var iteration = 0
        while (iteration < MAX_ITERATIONS && !cancelled) {
            iteration++
            coroutineContext.ensureActive()
            val reply = try {
                requestModel(currentPrompt, openAiTools)
            } catch (error: Exception) {
                logSink(AiMessage(AiRole.System, "Provider error: ${error.message}"))
                return@withContext
            }
            val text = reply.optString("text")
            if (text.isNotBlank()) {
                logSink(AiMessage(AiRole.Assistant, text.trim()))
            }
            val calls = reply.optJSONArray("toolCalls")
            if (calls == null || calls.length() == 0) {
                return@withContext
            }
            val observations = JSONArray()
            for (index in 0 until calls.length()) {
                if (cancelled) return@withContext
                val call = calls.optJSONObject(index) ?: continue
                val name = call.optString("name")
                val arguments = call.optJSONObject("arguments") ?: JSONObject()
                logSink(AiMessage(AiRole.Tool, summarizeArgs(name, arguments), name))
                val result = toolExecutor(name, arguments, mode)
                val ok = result.optBoolean("ok", false)
                val payload = if (ok) {
                    result.optJSONObject("data")?.toString() ?: result.toString()
                } else {
                    "error: ${result.optString("error", "failed")}"
                }
                logSink(
                    AiMessage(
                        AiRole.Tool,
                        if (ok) "ok ${payload.take(400)}" else payload.take(400),
                        name
                    )
                )
                observations.put(
                    JSONObject()
                        .put("name", name)
                        .put("ok", ok)
                        .put("result", payload)
                )
            }
            currentPrompt = "Tool results: ${observations}. Continue with the user's request, or say what is done."
        }
        if (!cancelled) {
            logSink(AiMessage(AiRole.System, "Stopped after $MAX_ITERATIONS steps to keep the session bounded."))
        }
    }

    // --------------------------------------------------------------- transport

    /** Gemini function declarations from the last `tools` reply (null for other providers). */
    private var geminiSchemas: JSONArray? = null

    private suspend fun requestModel(prompt: String, tools: JSONArray): JSONObject =
        when (config.provider) {
            AiProvider.Gemini -> requestGemini(prompt)
            else -> requestOpenAi(prompt, tools)
        }

    private fun requestOpenAi(prompt: String, tools: JSONArray): JSONObject {
        val messages = JSONArray()
            .put(JSONObject().put("role", "system").put("content", systemPrompt()))
            .put(JSONObject().put("role", "user").put("content", prompt))
        val body = JSONObject()
            .put("model", config.model)
            .put("messages", messages)
            .put("temperature", config.temperature)
        if (tools.length() > 0) {
            body.put("tools", tools)
            body.put("tool_choice", "auto")
        }
        val endpoint = config.endpoint.trimEnd('/')
        val response = post("$endpoint/chat/completions", body, mapOf("Authorization" to "Bearer ${config.apiKey}"))
        val message = response.optJSONArray("choices")?.optJSONObject(0)?.optJSONObject("message")
            ?: return JSONObject().put("text", "Unreadable provider response: ${response.toString().take(200)}")
        val result = JSONObject().put("text", message.optString("content"))
        val calls = message.optJSONArray("tool_calls")
        if (calls != null && calls.length() > 0) {
            val parsed = JSONArray()
            for (index in 0 until calls.length()) {
                val call = calls.optJSONObject(index) ?: continue
                val function = call.optJSONObject("function") ?: continue
                val rawArgs = function.optString("arguments", "{}")
                parsed.put(
                    JSONObject()
                        .put("id", call.optString("id"))
                        .put("name", function.optString("name"))
                        .put("arguments", parseArguments(rawArgs))
                )
            }
            result.put("toolCalls", parsed)
        }
        return result
    }

    private fun requestGemini(prompt: String): JSONObject {
        val endpoint = config.endpoint.trimEnd('/')
        val url = "$endpoint/v1beta/models/${config.model}:generateContent?key=${config.apiKey}"
        val contents = JSONArray().put(
            JSONObject().put("role", "user").put("parts", JSONArray().put(JSONObject().put("text", prompt)))
        )
        val body = JSONObject()
            .put("contents", contents)
            .put("systemInstruction", JSONObject().put("parts", JSONArray().put(JSONObject().put("text", systemPrompt()))))
        geminiSchemas?.let { if (it.length() > 0) body.put("tools", it) }
        val response = post(url, body, emptyMap())
        val candidate = response.optJSONArray("candidates")?.optJSONObject(0)?.optJSONObject("content")
            ?: return JSONObject().put("text", "Unreadable provider response: ${response.toString().take(200)}")
        val parts = candidate.optJSONArray("parts") ?: JSONArray()
        val text = StringBuilder()
        val calls = JSONArray()
        for (index in 0 until parts.length()) {
            val part = parts.optJSONObject(index) ?: continue
            part.optString("text").takeIf { it.isNotBlank() }?.let { text.append(it) }
            val call = part.optJSONObject("functionCall") ?: continue
            calls.put(
                JSONObject()
                    .put("id", "call_$index")
                    .put("name", call.optString("name"))
                    .put("arguments", call.optJSONObject("args") ?: JSONObject())
            )
        }
        val result = JSONObject().put("text", text.toString())
        if (calls.length() > 0) result.put("toolCalls", calls)
        return result
    }

    private fun post(url: String, body: JSONObject, headers: Map<String, String>): JSONObject {
        val connection = URL(url).openConnection() as HttpURLConnection
        return try {
            connection.requestMethod = "POST"
            connection.connectTimeout = 20_000
            connection.readTimeout = 120_000
            connection.doOutput = true
            connection.setRequestProperty("Content-Type", "application/json")
            for ((key, value) in headers) connection.setRequestProperty(key, value)
            connection.outputStream.use { it.write(body.toString().toByteArray()) }
            val code = connection.responseCode
            val stream = if (code in 200..299) connection.inputStream else connection.errorStream
            val text = stream?.let {
                BufferedReader(InputStreamReader(it)).use { reader -> reader.readText() }
            }.orEmpty()
            if (code !in 200..299) {
                // Never surface the API key: only the provider's error body is shown.
                throw IllegalStateException("HTTP $code: ${text.take(300)}")
            }
            JSONObject(text)
        } finally {
            connection.disconnect()
        }
    }

    private fun parseArguments(raw: String): JSONObject = try {
        if (raw.isBlank()) JSONObject() else JSONObject(raw)
    } catch (error: Exception) {
        Log.w(TAG, "tool arguments were not valid JSON", error)
        JSONObject()
    }

    private fun summarizeArgs(name: String, arguments: JSONObject): String {
        val keys = arguments.keys().asSequence().take(4).joinToString(", ")
        return if (keys.isEmpty()) name else "$name($keys)"
    }

    private fun systemPrompt(): String = """
        You are the build agent inside BURHAN Engine, a native Android 3D game engine.
        You act only through the provided tools; never invent engine features.
        Current scene objects: ${sceneSummary()}.
        Rules:
        - Prefer a few well-chosen tool calls over many tiny ones.
        - Keep object names short and descriptive.
        - Every change is undoable; report what you changed.
        - If a tool fails, read the error and adapt instead of repeating the same call.
    """.trimIndent()

    companion object {
        private const val TAG = "AiAgent"
        private const val MAX_ITERATIONS = 8
    }
}
