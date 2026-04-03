/*
 * ai_api.c - HTTPS AI API client using libcurl + mbedTLS
 *
 * Supports Anthropic Messages API and OpenAI Chat Completions API.
 * Provider is selected at compile time via AI_PROVIDER in config.h.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <cjson/cJSON.h>
#include <conio/conio.h>

#include "ai_api.h"
#include "config.h"

/* ── Response accumulation buffer ────────────────────────────────────────── */

typedef struct {
    char  *buf;
    size_t used;
    size_t capacity;
} resp_ctx_t;

static size_t write_callback(void *ptr, size_t size, size_t nmemb, void *userdata) {
    resp_ctx_t *ctx  = (resp_ctx_t *)userdata;
    size_t      incoming = size * nmemb;

    /* Leave room for a null terminator; silently truncate if full */
    size_t space = ctx->capacity - ctx->used - 1;
    if (incoming > space)
        incoming = space;

    if (incoming > 0) {
        memcpy(ctx->buf + ctx->used, ptr, incoming);
        ctx->used += incoming;
        ctx->buf[ctx->used] = '\0';
    }

    /* Always return the full chunk size to avoid aborting the transfer */
    return size * nmemb;
}

/* ── curl verbose debug callback ─────────────────────────────────────────── */

/*
 * Writes curl's internal trace messages to conio in real time.
 * Because conio rendering is driven by the PVR VBL interrupt, these lines
 * appear on screen during curl_easy_perform() as curl progresses through
 * DNS → TCP connect → TLS handshake → HTTP transfer.
 *
 * The last line visible when the app hangs shows exactly where curl stopped.
 */
static int curl_debug_cb(CURL *handle, curl_infotype type,
                         char *data, size_t size, void *userptr) {
    (void)handle;
    (void)userptr;

    const char *prefix;
    switch (type) {
        case CURLINFO_TEXT:       prefix = "* "; break;
        case CURLINFO_HEADER_OUT: prefix = "> "; break;
        case CURLINFO_HEADER_IN:  prefix = "< "; break;
        default: return 0;  /* skip raw SSL/data bytes */
    }

    /* data may contain multiple newline-separated lines */
    const char *p   = data;
    const char *end = data + size;
    while (p < end) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        int len = nl ? (int)(nl - p) : (int)(end - p);

        /* Strip trailing \r */
        if (len > 0 && p[len - 1] == '\r')
            len--;

        /* 48 cols total; prefix is 2 chars → 46 chars of content */
        if (len > 46) len = 46;

        if (len > 0)
            printf("%s%.*s\n", prefix, len, p);

        p = nl ? nl + 1 : end;
    }
    return 0;
}

/* ── Static buffers (avoid large stack allocations) ──────────────────────── */

static char s_req_buf[REQUEST_BUF_SIZE];
static char s_resp_buf[RESPONSE_BUF_SIZE];

/* ── JSON request building ───────────────────────────────────────────────── */

static int build_request(const ai_message_t *history, int history_len) {
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return -1;

    cJSON_AddStringToObject(root, "model", AI_MODEL);
    cJSON_AddNumberToObject(root, "max_tokens", AI_MAX_TOKENS);

#if AI_PROVIDER == PROVIDER_ANTHROPIC
    /*
     * Anthropic Messages API:
     *   system is a top-level string field;
     *   messages is an array of {role, content} objects.
     */
    cJSON_AddStringToObject(root, "system", SYSTEM_PROMPT);

    cJSON *msgs = cJSON_AddArrayToObject(root, "messages");
    for (int i = 0; i < history_len; i++) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role",
            history[i].role == ROLE_USER ? "user" : "assistant");
        cJSON_AddStringToObject(m, "content", history[i].content);
        cJSON_AddItemToArray(msgs, m);
    }

#elif AI_PROVIDER == PROVIDER_OPENAI
    /*
     * OpenAI Chat Completions API:
     *   system is the first entry in the messages array.
     */
    cJSON *msgs = cJSON_AddArrayToObject(root, "messages");

    cJSON *sys = cJSON_CreateObject();
    cJSON_AddStringToObject(sys, "role", "system");
    cJSON_AddStringToObject(sys, "content", SYSTEM_PROMPT);
    cJSON_AddItemToArray(msgs, sys);

    for (int i = 0; i < history_len; i++) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role",
            history[i].role == ROLE_USER ? "user" : "assistant");
        cJSON_AddStringToObject(m, "content", history[i].content);
        cJSON_AddItemToArray(msgs, m);
    }
#endif

    int ok = cJSON_PrintPreallocated(root, s_req_buf, REQUEST_BUF_SIZE, 0);
    cJSON_Delete(root);
    return ok ? 0 : -1;
}

/* ── JSON response parsing ───────────────────────────────────────────────── */

static int parse_response(char *out, int out_size) {
    cJSON *root = cJSON_Parse(s_resp_buf);
    if (!root) {
        snprintf(out, out_size, "[JSON parse error]");
        return -1;
    }

    const char *text = NULL;

#if AI_PROVIDER == PROVIDER_ANTHROPIC
    /* Response: { "content": [ { "type": "text", "text": "..." } ] } */
    cJSON *content = cJSON_GetObjectItemCaseSensitive(root, "content");
    if (cJSON_IsArray(content)) {
        cJSON *first = cJSON_GetArrayItem(content, 0);
        if (first) {
            cJSON *t = cJSON_GetObjectItemCaseSensitive(first, "text");
            if (cJSON_IsString(t))
                text = t->valuestring;
        }
    }

#elif AI_PROVIDER == PROVIDER_OPENAI
    /* Response: { "choices": [ { "message": { "content": "..." } } ] } */
    cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    if (cJSON_IsArray(choices)) {
        cJSON *first = cJSON_GetArrayItem(choices, 0);
        if (first) {
            cJSON *msg = cJSON_GetObjectItemCaseSensitive(first, "message");
            if (msg) {
                cJSON *c = cJSON_GetObjectItemCaseSensitive(msg, "content");
                if (cJSON_IsString(c))
                    text = c->valuestring;
            }
        }
    }
#endif

    if (!text) {
        /* Try to surface any API error message */
        cJSON *err = cJSON_GetObjectItemCaseSensitive(root, "error");
        if (err) {
            cJSON *emsg = cJSON_GetObjectItemCaseSensitive(err, "message");
            if (cJSON_IsString(emsg))
                snprintf(out, out_size, "[API error: %s]", emsg->valuestring);
            else
                snprintf(out, out_size, "[API error]");
        } else {
            snprintf(out, out_size, "[Unexpected response format]");
        }
        cJSON_Delete(root);
        return -2;
    }

    strncpy(out, text, out_size - 1);
    out[out_size - 1] = '\0';
    cJSON_Delete(root);
    return 0;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

int ai_api_init(void) {
    CURLcode rc = curl_global_init(CURL_GLOBAL_ALL);
    return (rc == CURLE_OK) ? 0 : -1;
}

void ai_api_shutdown(void) {
    curl_global_cleanup();
}

int ai_api_call(const char *apikey,
                const ai_message_t *history, int history_len,
                char *out, int out_size) {
    /* Build the request JSON into s_req_buf */
    if (build_request(history, history_len) != 0) {
        snprintf(out, out_size, "[Failed to build request]");
        return -1;
    }

    /* Prepare the response buffer */
    s_resp_buf[0] = '\0';
    resp_ctx_t resp = { s_resp_buf, 0, RESPONSE_BUF_SIZE };

    /* Build auth header (curl_slist_append copies the string) */
    char auth_header[300];
#if AI_PROVIDER == PROVIDER_ANTHROPIC
    snprintf(auth_header, sizeof(auth_header), "x-api-key: %s", apikey);
#elif AI_PROVIDER == PROVIDER_OPENAI
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", apikey);
#endif

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth_header);
#if AI_PROVIDER == PROVIDER_ANTHROPIC
    headers = curl_slist_append(headers,
        "anthropic-version: " ANTHROPIC_VERSION);
#endif

    CURL *curl = curl_easy_init();
    if (!curl) {
        curl_slist_free_all(headers);
        snprintf(out, out_size, "[curl init failed]");
        return -2;
    }

    curl_easy_setopt(curl, CURLOPT_VERBOSE,        1L);
    curl_easy_setopt(curl, CURLOPT_DEBUGFUNCTION, curl_debug_cb);
    curl_easy_setopt(curl, CURLOPT_URL,           AI_ENDPOINT);
    /* Force HTTP/1.1 — Flycast BBA emulation drops h2 response frames */
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION,  CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_POST,          1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS,    s_req_buf);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER,    headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,    write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,        &resp);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT,   10L);  /* fail fast if no route */
    curl_easy_setopt(curl, CURLOPT_TIMEOUT,          60L);  /* overall cap */
    /* Disable connection reuse to keep memory simple on a single-use device */
    curl_easy_setopt(curl, CURLOPT_FORBID_REUSE,     1L);

#ifdef SKIP_SSL_VERIFY
    /* Emulator / development builds: skip TLS peer verification entirely.
       Do NOT ship a real API key in a binary built this way. */
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
#else
    curl_easy_setopt(curl, CURLOPT_CAINFO,        CACERT_PATH);
#endif

    CURLcode res = curl_easy_perform(curl);

    if (res != CURLE_OK) {
        long http_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        if (http_code)
            snprintf(out, out_size, "[curl error %d (HTTP %ld): %s]",
                     (int)res, http_code, curl_easy_strerror(res));
        else
            snprintf(out, out_size, "[curl error %d: %s]",
                     (int)res, curl_easy_strerror(res));
        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
        return -3;
    }

    return parse_response(out, out_size);
}
