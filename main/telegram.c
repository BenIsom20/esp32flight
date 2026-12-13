#include "telegram.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "http_util.h"
#include "isoms.h"
#include "settings.h"

static const char *TAG = "telegram";

#define POLL_MS        45000
#define POLL_FAIL_MS   60000
#define POLL_DENIED_MS (10 * 60 * 1000)
#define BATCH          5
#define BUF_SIZE       (96 * 1024)   /* PSRAM, only while polling */
#define TIMEOUT_MS     8000
#define REPLIES_MAX    3             /* per call, planes come first */

static int64_t s_offset;             /* first update Telegram still has to send */
static int64_t s_next_ms, s_reply_next_ms;
static int     s_batch = BATCH;
static char    s_token[sizeof(((settings_t *)0)->tg_token)];
/* read by the web and settings screens */
static const char *volatile s_state = "waiting for the first check";
static char    s_stranger[64];

/* 123456789:AA... ; anything else must not get into the URL */
static bool token_ok(const char *t)
{
    const char *colon = strchr(t, ':');
    if (colon == NULL || colon == t || strlen(colon) < 20) {
        return false;
    }
    for (const char *c = t; *c != '\0'; c++) {
        if (!isalnum((unsigned char)*c) && *c != ':' && *c != '_' && *c != '-') {
            return false;
        }
    }
    return true;
}

void telegram_status(char *out, int size)
{
    const char *t = settings_get()->tg_token;
    const char *st = t[0] == '\0' ? "off, no bot token" :
                     !token_ok(t) ? "this does not look like a bot token" : s_state;
    if (s_stranger[0] != '\0') {
        snprintf(out, (size_t)size, "%s. Not approved: %s", st, s_stranger);
    } else {
        strlcpy(out, st, (size_t)size);
    }
}

/* Display name of an approved sender from "id=Name, id=Name" */
static bool sender_name(int64_t id, char *name, int size)
{
    const char *p = settings_get()->tg_senders;
    while (*p != '\0') {
        p += strspn(p, " ,;\r\n");
        size_t len = strcspn(p, ",;\r\n");
        char *end;
        long long v = strtoll(p, &end, 10);
        if (end != p && v == id) {
            char raw[48] = "";
            end += strspn(end, " ");
            if (*end == '=') {
                end++;
                snprintf(raw, sizeof(raw), "%.*s", (int)(p + len - end), end);
            }
            if (isoms_clean_text(raw, name, size) == 0) {
                strlcpy(name, "Family", (size_t)size);
            }
            return true;
        }
        p += len;
    }
    return false;
}

static esp_err_t api_call(const char *method, const cJSON *body, char *buf, size_t size)
{
    char url[sizeof("https://api.telegram.org/bot/") + sizeof(s_token) + 16];
    snprintf(url, sizeof(url), "https://api.telegram.org/bot%s/%s", s_token, method);
    buf[0] = '\0';
    char *json = cJSON_PrintUnformatted(body);
    if (json == NULL) {
        return ESP_FAIL;
    }
    esp_err_t err = http_post_to_buffer_t(url, json, buf, size, TIMEOUT_MS);
    free(json);
    return err;
}

/* True when it is settled: sent, or Telegram will never take it (the sender
 * blocked the bot). False means try again later. */
static bool send_text(int64_t chat, int64_t reply_to, const char *text)
{
    cJSON *b = cJSON_CreateObject();
    char id[24], resp[512];
    snprintf(id, sizeof(id), "%lld", (long long)chat);
    cJSON_AddStringToObject(b, "chat_id", id);
    cJSON_AddStringToObject(b, "text", text);
    if (reply_to != 0) {
        cJSON *r = cJSON_AddObjectToObject(b, "reply_parameters");
        cJSON_AddNumberToObject(r, "message_id", (double)reply_to);
        cJSON_AddBoolToObject(r, "allow_sending_without_reply", true);
    }
    esp_err_t err = api_call("sendMessage", b, resp, sizeof(resp));
    cJSON_Delete(b);
    /* a cut-off answer (ESP_ERR_NO_MEM in the app build) was still a yes */
    return err == ESP_OK || err == ESP_ERR_NO_MEM || err == ESP_ERR_HTTP_BASE + 400 ||
           err == ESP_ERR_HTTP_BASE + 403;
}

static void greet(int64_t chat, const char *name)
{
    char msg[360];
    snprintf(msg, sizeof(msg),
             "Welcome aboard the Isoms airline, %s! Every message you send here flies to " ISOMS_OWNER
             " and stays sealed until it lands, %d minutes later.\n\n"
             "/urgent followed by your message is the express flight: it lands in a minute.",
             name, ISOMS_FLIGHT_S / 60);
    send_text(chat, 0, msg);
}

/* Someone who is not on the list gets told once how to get on it */
static void stranger(int64_t chat, const char *first_name)
{
    static int64_t told[8];
    static int at;
    char name[32];
    isoms_clean_text(first_name, name, sizeof(name));
    snprintf(s_stranger, sizeof(s_stranger), "%s, ID %lld", name[0] ? name : "someone",
             (long long)chat);
    for (int i = 0; i < 8; i++) {
        if (told[i] == chat) {
            return;
        }
    }
    told[at] = chat;
    at = (at + 1) % 8;
    char msg[96];
    snprintf(msg, sizeof(msg), "This is a private airline. Your ID is %lld.", (long long)chat);
    send_text(chat, 0, msg);
}

/* False only when the message could not be stored: then it must not be
 * confirmed, so that Telegram keeps it. */
static bool take_message(int64_t update_id, const cJSON *m)
{
    const cJSON *chat = cJSON_GetObjectItem(m, "chat");
    const cJSON *type = cJSON_GetObjectItem(chat, "type");
    const cJSON *id = cJSON_GetObjectItem(chat, "id");
    const cJSON *mid = cJSON_GetObjectItem(m, "message_id");
    const cJSON *date = cJSON_GetObjectItem(m, "date");
    if (!cJSON_IsNumber(id) || !cJSON_IsNumber(mid) || !cJSON_IsNumber(date) ||
        !cJSON_IsString(type) || strcmp(type->valuestring, "private") != 0) {
        return true;   /* groups and channels are none of our business */
    }
    /* in a private chat the chat ID is the sender's own ID */
    int64_t chat_id = (int64_t)id->valuedouble;
    int64_t msg_id = (int64_t)mid->valuedouble;
    char name[24];
    if (!sender_name(chat_id, name, sizeof(name))) {
        const cJSON *fn = cJSON_GetObjectItem(chat, "first_name");
        stranger(chat_id, cJSON_IsString(fn) ? fn->valuestring : "");
        return true;
    }

    const cJSON *text = cJSON_GetObjectItem(m, "text");
    const char *t = cJSON_IsString(text) ? text->valuestring : "";
    int32_t dur = ISOMS_FLIGHT_S;
    if (t[0] == '/') {
        if (strcspn(t, " \n@") != 7 || strncmp(t, "/urgent", 7) != 0) {
            greet(chat_id, name);
            return true;
        }
        t += strcspn(t, " \n");
        dur = ISOMS_URGENT_S;
    }
    size_t size = strlen(t) + 1;   /* cleaning never makes it longer */
    char *clean = heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                          MALLOC_CAP_8BIT);
    if (clean == NULL) {
        return false;
    }
    bool ok = true;
    if (isoms_clean_text(t, clean, (int)size) == 0) {
        send_text(chat_id, msg_id,
                  dur == ISOMS_URGENT_S
                      ? "Put your message behind /urgent, all in one go."
                      : "Isoms flights carry words only for now, no pictures and no emoji. "
                        "This one stayed at the gate.");
    } else if (isoms_add(name, clean, (int64_t)date->valuedouble, dur, update_id, chat_id,
                         msg_id) == ISOMS_FAILED) {
        ESP_LOGE(TAG, "could not store a message, leaving it with Telegram");
        ok = false;
    }
    free(clean);
    return ok;
}

/* Returns the milliseconds until the next check */
static int fetch(void)
{
    char *buf = heap_caps_malloc(BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        return POLL_FAIL_MS;
    }
    cJSON *b = cJSON_CreateObject();
    if (s_offset != 0) {
        cJSON_AddNumberToObject(b, "offset", (double)s_offset);
    }
    cJSON_AddNumberToObject(b, "limit", s_batch);
    cJSON *au = cJSON_AddArrayToObject(b, "allowed_updates");
    cJSON_AddItemToArray(au, cJSON_CreateString("message"));
    esp_err_t err = api_call("getUpdates", b, buf, BUF_SIZE);
    cJSON_Delete(b);

    int next = POLL_FAIL_MS;
    cJSON *root = err == ESP_OK ? cJSON_Parse(buf) : NULL;
    const cJSON *res = cJSON_GetObjectItem(root, "result");
    if (err == ESP_ERR_HTTP_BASE + 401 || err == ESP_ERR_HTTP_BASE + 404) {
        s_state = "Telegram does not accept the bot token";
        next = POLL_DENIED_MS;
    } else if (err == ESP_ERR_HTTP_BASE + 409) {
        s_state = "another program is using this bot";
    } else if (err != ESP_OK && err != ESP_ERR_NO_MEM) {
        s_state = "no connection to Telegram";
    } else if (!cJSON_IsArray(res)) {
        /* most likely cut off, several very long messages at once: take them
         * one by one, and skip one that does not even fit alone */
        const char *id = s_batch == 1 ? strstr(buf, "\"update_id\":") : NULL;
        if (id != NULL) {
            s_offset = strtoll(id + 12, NULL, 10) + 1;
            ESP_LOGW(TAG, "skipped an update that does not fit");
        }
        if (s_batch != 1) {
            next = 0;
        }
        s_batch = 1;
    } else {
        s_state = "connected";
        next = POLL_MS;
        bool stored = true;
        const cJSON *u;
        cJSON_ArrayForEach(u, res) {
            const cJSON *uid = cJSON_GetObjectItem(u, "update_id");
            const cJSON *m = cJSON_GetObjectItem(u, "message");
            if (!cJSON_IsNumber(uid)) {
                continue;
            }
            int64_t update_id = (int64_t)uid->valuedouble;
            if (cJSON_IsObject(m) && !take_message(update_id, m)) {
                s_state = "a message cannot be saved";
                stored = false;
                break;
            }
            s_offset = update_id + 1;   /* confirms it on the next check */
        }
        if (stored && cJSON_GetArraySize(res) >= s_batch) {
            next = 0;                   /* there may be more */
        } else {
            s_batch = BATCH;
        }
    }
    cJSON_Delete(root);
    free(buf);
    return next;
}

static bool send_reply(const isoms_reply_t *r)
{
    char msg[112];
    int left = isoms_seconds_left(&r->f);
    if (r->opened) {
        strlcpy(msg, ISOMS_OWNER " opened your message.", sizeof(msg));
    } else if (left == 0) {
        snprintf(msg, sizeof(msg), "Isoms Flight %u has landed and waits for " ISOMS_OWNER ".",
                 (unsigned)r->f.no);
    } else {
        snprintf(msg, sizeof(msg), "Isoms Flight %u has departed. Lands in %d min.",
                 (unsigned)r->f.no, ((left < 0 ? (int)r->f.dur_s : left) + 59) / 60);
    }
    return send_text(r->chat_id, r->msg_id, msg);
}

void telegram_poll(void)
{
    isoms_tick();
    isoms_save();
    const char *token = settings_get()->tg_token;
    if (!token_ok(token)) {
        return;
    }
    int64_t now = esp_timer_get_time() / 1000;
    if (strcmp(token, s_token) != 0) {
        strlcpy(s_token, token, sizeof(s_token));   /* another bot counts from elsewhere */
        s_offset = 0;
        s_next_ms = s_reply_next_ms = 0;
    }
    if (now >= s_next_ms) {
        int wait = fetch();
        s_next_ms = esp_timer_get_time() / 1000 + wait;
    }
    isoms_reply_t r;
    for (int i = 0; i < REPLIES_MAX && now >= s_reply_next_ms && isoms_next_reply(&r); i++) {
        if (!send_reply(&r)) {
            s_reply_next_ms = esp_timer_get_time() / 1000 + POLL_FAIL_MS;
            break;
        }
        isoms_reply_done(r.f.no, r.opened);
    }
    isoms_save();
}
