/*
 * ai_api.h - HTTPS AI API client for dc-aichat
 */

#ifndef AI_API_H
#define AI_API_H

#include "config.h"

/* ── Message roles ───────────────────────────────────────────────────────── */

#define ROLE_USER      0
#define ROLE_ASSISTANT 1

/* ── Single conversation message ─────────────────────────────────────────── */

typedef struct {
    int  role;
    char content[MAX_MSG_LEN + 1];
} ai_message_t;

/* ── Public API ──────────────────────────────────────────────────────────── */

/*
 * Call once before ai_api_call().
 * Returns 0 on success, negative on error.
 */
int ai_api_init(void);

/*
 * Release curl global state. Call on exit.
 */
void ai_api_shutdown(void);

/*
 * Send the conversation history (including the latest user message) to the
 * configured AI provider and write the assistant reply into out[0..out_size-1].
 *
 * history      - array of messages, alternating user/assistant
 * history_len  - number of entries in history (must end with ROLE_USER)
 * apikey       - null-terminated API key string
 * out          - caller-supplied buffer for the response text
 * out_size     - size of out buffer in bytes
 *
 * Returns 0 on success, negative on failure.
 * On API-level errors the error description is written into out.
 */
int ai_api_call(const char *apikey,
                const ai_message_t *history, int history_len,
                char *out, int out_size);

#endif /* AI_API_H */
