/*
 * main.c - dc-aichat: AI chatbot for Sega Dreamcast
 *
 * Hardware requirements:
 *   - Broadband Adapter (BBA) for networking
 *   - Dreamcast keyboard peripheral for text input
 *
 * Before building, populate the romdisk/:
 *   romdisk/apikey.txt  - your API key (one line, no trailing spaces)
 *   romdisk/cacert.pem  - CA bundle from https://curl.se/ca/cacert.pem
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <kos.h>
#include <kos/net.h>
#include <conio/conio.h>

#include "config.h"
#include "ai_api.h"

/* KOS startup flags: enable default subsystems + network (BBA/DHCP) */
KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);

/* ── Conversation history ────────────────────────────────────────────────── */

/*
 * We keep at most MAX_HISTORY_PAIRS * 2 messages (user + assistant each pair).
 * When we exceed that, the oldest pair is evicted from the front.
 */
static ai_message_t history[MAX_HISTORY_PAIRS * 2];
static int          history_len = 0;

static void history_append(int role, const char *text) {
    if (history_len == MAX_HISTORY_PAIRS * 2) {
        /* Evict oldest pair */
        memmove(history, history + 2,
                (history_len - 2) * sizeof(ai_message_t));
        history_len -= 2;
    }
    history[history_len].role = role;
    strncpy(history[history_len].content, text, MAX_MSG_LEN);
    history[history_len].content[MAX_MSG_LEN] = '\0';
    history_len++;
}

/* ── Word-wrapped conio output ───────────────────────────────────────────── */

/*
 * Print a string to conio, wrapping at wrap_col characters.
 * Long words are hard-broken at the column limit.
 */
static void conio_puts_wrapped(const char *str, int wrap_col) {
    int col = 0;
    const char *p = str;

    while (*p) {
        if (*p == '\n') {
            conio_putch('\n');
            col = 0;
            p++;
            continue;
        }

        /* Find the end of the current word */
        const char *word_end = p;
        while (*word_end && *word_end != ' ' && *word_end != '\n')
            word_end++;
        int word_len = (int)(word_end - p);

        /* If the word fits on this line, print it; otherwise wrap first */
        if (col > 0 && col + word_len > wrap_col) {
            conio_putch('\n');
            col = 0;
        }

        /* Print the word (hard-break if it's longer than a full line) */
        while (p < word_end) {
            if (col == wrap_col) {
                conio_putch('\n');
                col = 0;
            }
            conio_putch(*p++);
            col++;
        }

        /* Print trailing space if present */
        if (*p == ' ') {
            if (col < wrap_col) {
                conio_putch(' ');
                col++;
            }
            p++;
        }
    }
}

/* ── API key loading ─────────────────────────────────────────────────────── */

static int load_apikey(char *buf, int buf_size) {
    FILE *f = fopen(APIKEY_PATH, "r");
    if (!f)
        return -1;

    if (!fgets(buf, buf_size, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);

    /* Strip trailing whitespace / newlines */
    int len = (int)strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                        buf[len - 1] == ' '))
        buf[--len] = '\0';

    return (len > 0) ? 0 : -1;
}

/* ── Entry point ─────────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    char apikey[256];
    char user_buf[MAX_INPUT_LEN + 1];
    char resp_buf[MAX_MSG_LEN + 1];

    /* Allow pressing START on a controller to exit */
    cont_btn_callback(0, CONT_START, (cont_btn_callback_t)arch_exit);

    /* Initialise the PVR (GPU) then the conio terminal */
    pvr_init_defaults();
    conio_init(CONIO_TTY_PVR, CONIO_INPUT_LINE);
    conio_set_theme(CONIO_THEME_MATRIX);

    /* ── Splash ── */
    conio_printf("DC-AI Chat v" APP_VERSION "\n");
    conio_printf("Provider : " AI_PROVIDER_NAME "\n");
    conio_printf("Model    : " AI_MODEL "\n");
    conio_printf("\n");

    /* ── Load API key ── */
    conio_printf("Loading API key from " APIKEY_PATH "...\n");
    if (load_apikey(apikey, sizeof(apikey)) != 0) {
        conio_printf("ERROR: could not read " APIKEY_PATH "\n");
        conio_printf("Create the file with your API key and rebuild.\n");
        thd_sleep(10000);
        return 1;
    }
    conio_printf("API key loaded.\n");

    /* ── Initialise curl / TLS ── */
    conio_printf("Initializing HTTPS client...\n");
    if (ai_api_init() != 0) {
        conio_printf("ERROR: curl global init failed.\n");
        thd_sleep(5000);
        return 1;
    }

    /* ── Wait for DHCP to settle ── */
    conio_printf("Waiting for network (DHCP)...\n");
    thd_sleep(5000);

    /* ── Print network status and ensure DNS is configured ── */
    if (!net_default_dev) {
        conio_printf("ERROR: No network device found.\n");
        conio_printf("Check BBA is present / Flycast BBA is enabled.\n");
        thd_sleep(10000);
        return 1;
    }

    conio_printf("IP  : %d.%d.%d.%d\n",
        net_default_dev->ip_addr[0], net_default_dev->ip_addr[1],
        net_default_dev->ip_addr[2], net_default_dev->ip_addr[3]);
    conio_printf("GW  : %d.%d.%d.%d\n",
        net_default_dev->gateway[0], net_default_dev->gateway[1],
        net_default_dev->gateway[2], net_default_dev->gateway[3]);

    /* If DHCP didn't supply a DNS server, fall back to Google's.
       Without this, gethostbyname() will hang indefinitely. */
    if (!net_default_dev->dns[0]) {
        net_default_dev->dns[0] = 8;
        net_default_dev->dns[1] = 8;
        net_default_dev->dns[2] = 8;
        net_default_dev->dns[3] = 8;
        conio_printf("DNS : (none from DHCP, using 8.8.8.8)\n");
    } else {
        conio_printf("DNS : %d.%d.%d.%d\n",
            net_default_dev->dns[0], net_default_dev->dns[1],
            net_default_dev->dns[2], net_default_dev->dns[3]);
    }
    conio_printf("\n");

    conio_printf("\nReady!  Type a message and press Enter.\n");
    conio_printf("(Press START on a controller to quit.)\n");
    conio_printf("----------------------------------------\n\n");

    /* ── Main chat loop ── */
    for (;;) {
        /* Prompt */
        conio_printf("You: ");
        if (conio_input_getline(-1, user_buf, MAX_INPUT_LEN) != 0)
            continue;
        if (user_buf[0] == '\0')
            continue;
        conio_printf("\n");

        /* Add user message to history */
        history_append(ROLE_USER, user_buf);

        /* Show status */
        conio_printf("[Thinking...]\n");

        /* Call the API */
        int rc = ai_api_call(apikey, history, history_len,
                             resp_buf, sizeof(resp_buf));

        if (rc != 0) {
            /* ai_api_call writes an error description into resp_buf */
            conio_printf("Error: %s\n\n", resp_buf);
            /* Remove the failed user message so history stays consistent */
            history_len--;
            continue;
        }

        /* Display the response, word-wrapped at 46 columns */
        conio_printf("AI: ");
        conio_puts_wrapped(resp_buf, 44);
        conio_printf("\n\n");

        /* Add assistant response to history */
        history_append(ROLE_ASSISTANT, resp_buf);
    }

    ai_api_shutdown();
    return 0;
}
