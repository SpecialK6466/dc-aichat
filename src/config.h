/*
 * config.h - Compile-time configuration for dc-aichat
 *
 * To switch providers, change AI_PROVIDER below and rebuild.
 * To change limits, adjust the constants at the bottom.
 */

#ifndef CONFIG_H
#define CONFIG_H

/* ── Provider selection ─────────────────────────────────────────────────── */

#define PROVIDER_ANTHROPIC 1
#define PROVIDER_OPENAI    2

#ifndef AI_PROVIDER
#define AI_PROVIDER PROVIDER_ANTHROPIC
#endif

/* ── Provider-specific settings ─────────────────────────────────────────── */

#if AI_PROVIDER == PROVIDER_ANTHROPIC

#define AI_PROVIDER_NAME  "Anthropic"
#define AI_ENDPOINT       "https://api.anthropic.com/v1/messages"
#define AI_MODEL          "claude-haiku-4-5-20251001"
#define ANTHROPIC_VERSION "2023-06-01"

#elif AI_PROVIDER == PROVIDER_OPENAI

#define AI_PROVIDER_NAME  "OpenAI"
#define AI_ENDPOINT       "https://api.openai.com/v1/chat/completions"
#define AI_MODEL          "gpt-4o-mini"

#else
#error "Unknown AI_PROVIDER — set to PROVIDER_ANTHROPIC or PROVIDER_OPENAI"
#endif

/* ── System prompt ───────────────────────────────────────────────────────── */

#define SYSTEM_PROMPT \
    "You are a helpful AI assistant running on a Sega Dreamcast game console. " \
    "Keep responses brief and concise — the screen is small."

/* ── Memory / conversation limits ───────────────────────────────────────── */

/* Number of user/assistant exchange pairs to retain in context */
#define MAX_HISTORY_PAIRS  3

/* Max characters for a single message (user or assistant) */
#define MAX_MSG_LEN        1024

/* Max characters accepted from the keyboard per turn */
#define MAX_INPUT_LEN      240   /* conio input buffer is 256 */

/* Response receive buffer (bytes) */
#define RESPONSE_BUF_SIZE  (32 * 1024)

/* Request JSON buffer (bytes) */
#define REQUEST_BUF_SIZE   8192

/* Max tokens to request from the API */
#define AI_MAX_TOKENS      300

/* ── Paths (romdisk) ─────────────────────────────────────────────────────── */

#define APIKEY_PATH  "/rd/apikey.txt"
#define CACERT_PATH  "/rd/cacert.pem"

/* ── App version ─────────────────────────────────────────────────────────── */

#define APP_VERSION "0.1"

#endif /* CONFIG_H */
