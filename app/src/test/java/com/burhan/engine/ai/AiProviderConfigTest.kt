package com.burhan.engine.ai

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Pure-JVM tests for provider configuration.
 *
 * They guard the two things that break silently in a BYO-key app: a provider default that is
 * empty (so the request URL becomes invalid) and a model id that drifts away from the endpoint
 * the provider expects.
 */
class AiProviderConfigTest {

    @Test
    fun everyProviderHasEndpointAndModel() {
        AiProvider.entries.forEach { provider ->
            if (provider == AiProvider.Compatible) return@forEach // user-supplied by design
            assertTrue("${provider.name} endpoint", provider.defaultEndpoint.startsWith("https://"))
            assertTrue("${provider.name} model", provider.defaultModel.isNotBlank())
        }
    }

    @Test
    fun openAiCompatibleEndpointHasNoTrailingSlash() {
        // The agent appends "/chat/completions" itself.
        assertFalse(AiProvider.OpenAI.defaultEndpoint.endsWith("/"))
        assertFalse(AiProvider.Gemini.defaultEndpoint.endsWith("/"))
    }

    @Test
    fun configurationIsValueType() {
        val config = AiAgentConfig(
            provider = AiProvider.Gemini,
            endpoint = AiProvider.Gemini.defaultEndpoint,
            model = "gemini-2.0-flash",
            apiKey = "test-key"
        )
        assertEquals(0.4, config.temperature, 1e-9)
        assertEquals(config, config.copy())
    }
}
