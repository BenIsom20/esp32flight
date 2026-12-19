#include "telegram.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "http_util.h"
#include "isoms.h"
#include "jpeg_dec.h"
#include "lvgl_port.h"
#include "settings.h"

static const char *TAG = "telegram";

#define POLL_MS        45000
#define POLL_FAIL_MS   60000
#define POLL_DENIED_MS (10 * 60 * 1000)
#define BATCH          5
#define BUF_SIZE       (96 * 1024)   /* PSRAM, only while polling */
#define TIMEOUT_MS     8000
#define PHOTO_SIDE     800           /* the screen is 800 wide, and Telegram's larger
                                        sizes are progressive JPEGs we cannot read */
#define PHOTO_SIDE_MIN 200           /* below that it is only a thumbnail */
#define PHOTO_TRIES    3
#define REPLIES_MAX    3             /* per call, planes come first */

static int64_t s_offset;             /* first update Telegram still has to send */
static int64_t s_next_ms, s_reply_next_ms;
static int     s_batch = BATCH;
static char    s_token[sizeof(((settings_t *)0)->tg_token)];
/* read by the web and settings screens */
static const char *volatile s_state = "waiting for the first check";
static char    s_stranger[64];
static int     s_photo_fails;
static bool    s_photo_taken;        /* one per call, they take a few seconds */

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

/* ---------- approved senders: "id=Name, id=Name:minutes" ---------- */

#define MIN_DEFAULT (ISOMS_FLIGHT_S / 60)

typedef struct {
    int64_t     id;
    const char *name;                /* not terminated */
    int         name_len;
    int         minutes;
    const char *body_end, *end;      /* without and with the minutes */
} sender_t;

/* The next one at or after *p, which moves on behind it */
static bool sender_next(const char **p, sender_t *s)
{
    for (;;) {
        *p += strspn(*p, " ,;\r\n");
        if (**p == '\0') {
            return false;
        }
        const char *at = *p, *end = at + strcspn(at, ",;\r\n");
        *p = end;
        char *num_end;
        s->id = strtoll(at, &num_end, 10);
        if (num_end == at) {
            continue;
        }
        while (end[-1] == ' ') {
            end--;
        }
        s->end = s->body_end = end;
        s->minutes = MIN_DEFAULT;
        const char *d = end;
        while (d > num_end && isdigit((unsigned char)d[-1])) {
            d--;
        }
        if (d < end && end - d <= 4 && d > num_end && d[-1] == ':') {
            s->minutes = atoi(d);
            s->minutes = s->minutes > TELEGRAM_MIN_MAX ? TELEGRAM_MIN_MAX : s->minutes;
            s->body_end = d - 1;
        }
        s->name = num_end + strspn(num_end, " ");
        if (s->name < s->body_end && *s->name == '=') {
            s->name++;
        }
        s->name_len = s->name < s->body_end ? (int)(s->body_end - s->name) : 0;
        return true;
    }
}

static void sender_label(const sender_t *s, char *name, int size)
{
    char raw[48];
    snprintf(raw, sizeof(raw), "%.*s", s->name_len, s->name);
    if (isoms_clean_text(raw, name, size) == 0) {
        strlcpy(name, "Family", (size_t)size);
    }
}

static bool sender_at(int i, sender_t *s)
{
    const char *p = settings_get()->tg_senders;
    do {
        if (!sender_next(&p, s)) {
            return false;
        }
    } while (i-- > 0);
    return true;
}

bool telegram_sender(int i, char *name, int size, int *minutes)
{
    sender_t s;
    if (!sender_at(i, &s)) {
        return false;
    }
    sender_label(&s, name, size);
    *minutes = s.minutes;
    return true;
}

bool telegram_set_minutes(int i, int minutes)
{
    sender_t s;
    char *list = settings_get()->tg_senders;
    if (!sender_at(i, &s)) {
        return false;
    }
    char num[16] = "";
    if (minutes != MIN_DEFAULT) {
        snprintf(num, sizeof(num), ":%d", minutes);
    }
    size_t at = (size_t)(s.body_end - list), from = (size_t)(s.end - list);
    size_t tail = strlen(list + from) + 1, n = strlen(num);
    if (at + n + tail > sizeof(settings_get()->tg_senders)) {
        return false;
    }
    memmove(list + at + n, list + from, tail);
    memcpy(list + at, num, n);
    return true;
}

/* Display name and flight time of an approved sender */
static bool sender_find(int64_t id, char *name, int size, int *minutes)
{
    sender_t s;
    bool hit = false;
    lvgl_port_lock(-1);              /* the screen may be changing a flight time */
    const char *p = settings_get()->tg_senders;
    while (!hit && sender_next(&p, &s)) {
        hit = s.id == id;
    }
    if (hit) {
        sender_label(&s, name, size);
        *minutes = s.minutes;
    }
    lvgl_port_unlock();
    return hit;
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

static void greet(int64_t chat, const char *name, int minutes)
{
    char msg[320], when[32] = " within a minute";
    if (minutes > 0) {
        snprintf(when, sizeof(when), ", %d minute%s later", minutes, minutes == 1 ? "" : "s");
    }
    snprintf(msg, sizeof(msg),
             "Welcome aboard the Isoms airline, %s! Every message and photo you send here flies to " ISOMS_OWNER
             " and stays sealed until it lands%s.\n\n"
             "To send words with a photo, write them in the caption.",
             name, when);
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

typedef enum { PHOTO_OK, PHOTO_RETRY, PHOTO_BAD } photo_res_t;

typedef struct {
    FILE  *f;
    size_t len;
    bool   big;      /* over ISOMS_PHOTO_MAX: a smaller size may do */
    bool   failed;   /* could not write it */
} download_t;

/* Each piece goes to flash as it comes: the photo is never whole in RAM */
static bool download_chunk(const char *data, size_t n, void *ctx)
{
    download_t *d = ctx;
    if (d->len + n > ISOMS_PHOTO_MAX) {
        d->big = true;
        return false;
    }
    if (fwrite(data, 1, n, d->f) != n) {
        d->failed = true;
        return false;
    }
    d->len += n;
    return true;
}

/* Download the best size this device can show into ISOMS_PHOTO_NEW */
static photo_res_t get_photo(const cJSON *sizes, size_t *len)
{
    photo_res_t res = PHOTO_BAD;
    char *ans = malloc(1024);
    if (ans == NULL) {
        return PHOTO_RETRY;
    }
    for (int limit = PHOTO_SIDE; res == PHOTO_BAD;) {
        const cJSON *p, *best = NULL;
        int side = PHOTO_SIDE_MIN - 1;
        cJSON_ArrayForEach(p, sizes) {
            const cJSON *w = cJSON_GetObjectItem(p, "width"), *h = cJSON_GetObjectItem(p, "height");
            const cJSON *id = cJSON_GetObjectItem(p, "file_id");
            if (cJSON_IsNumber(w) && cJSON_IsNumber(h) && cJSON_IsString(id)) {
                int s = w->valueint > h->valueint ? w->valueint : h->valueint;
                if (s <= limit && s > side) {
                    side = s;
                    best = id;
                }
            }
        }
        if (best == NULL) {
            break;
        }
        limit = side - 1;    /* when this one is no good, a smaller one may be */

        cJSON *b = cJSON_CreateObject();
        cJSON_AddStringToObject(b, "file_id", best->valuestring);
        esp_err_t err = api_call("getFile", b, ans, 1024);
        cJSON_Delete(b);
        if (err == ESP_ERR_HTTP_BASE + 400) {
            continue;
        }
        cJSON *root = err == ESP_OK ? cJSON_Parse(ans) : NULL;
        const cJSON *path = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "result"), "file_path");
        char url[sizeof("https://api.telegram.org/file/bot/") + sizeof(s_token) + 96];
        bool ok = cJSON_IsString(path) && strlen(path->valuestring) < 96 &&
                  strpbrk(path->valuestring, " %?#\r\n") == NULL;
        if (ok) {
            snprintf(url, sizeof(url), "https://api.telegram.org/file/bot%s/%s", s_token,
                     path->valuestring);
        }
        cJSON_Delete(root);
        if (!ok) {
            res = PHOTO_RETRY;
            continue;
        }
        download_t d = { .f = fopen(ISOMS_PHOTO_NEW, "wb") };
        err = d.f != NULL ? http_get_stream(url, NULL, NULL, download_chunk, &d, TIMEOUT_MS)
                          : ESP_FAIL;
        if (d.f != NULL && fclose(d.f) != 0) {
            d.failed = true;
        }
        int w, h;
        FILE *f;
        if (d.big) {
            continue;        /* too large */
        } else if (err != ESP_OK || d.failed || d.len == 0) {
            res = PHOTO_RETRY;
        } else if ((f = fopen(ISOMS_PHOTO_NEW, "rb")) != NULL &&
                   (ok = jpeg_size_file(f, &w, &h), fclose(f), ok)) {
            res = PHOTO_OK;
            *len = d.len;
        } else {
            ESP_LOGW(TAG, "cannot read the %d px photo, trying a smaller one", side);
        }
    }
    free(ans);
    if (res != PHOTO_OK) {
        unlink(ISOMS_PHOTO_NEW);
    }
    return res;
}

/* The pictures of an album are messages of their own and only one of them has
 * the caption: the others get it too. */
static const char *album_caption(const cJSON *m, const char *caption)
{
    static char id[24], *text;
    const cJSON *g = cJSON_GetObjectItem(m, "media_group_id");
    if (!cJSON_IsString(g)) {
        return caption;
    }
    if (strcmp(id, g->valuestring) != 0) {
        strlcpy(id, g->valuestring, sizeof(id));
        free(text);
        text = NULL;
    }
    if (caption[0] == '\0') {
        return text != NULL ? text : "";
    }
    size_t n = strlen(caption) + 1;
    free(text);
    text = heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT);
    if (text != NULL) {
        memcpy(text, caption, n);
    }
    return caption;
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
    int minutes;
    if (!sender_find(chat_id, name, sizeof(name), &minutes)) {
        const cJSON *fn = cJSON_GetObjectItem(chat, "first_name");
        stranger(chat_id, cJSON_IsString(fn) ? fn->valuestring : "");
        return true;
    }

    const cJSON *photo = cJSON_GetObjectItem(m, "photo");
    bool pic = cJSON_IsArray(photo);
    const cJSON *text = cJSON_GetObjectItem(m, pic ? "caption" : "text");
    const char *t = cJSON_IsString(text) ? text->valuestring : "";
    if (pic) {
        t = album_caption(m, t);
    }
    if (t[0] == '/' && !pic) {
        greet(chat_id, name, minutes);
        return true;
    }
    size_t size = strlen(t) + 1;   /* cleaning never makes it longer */
    char *clean = heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                          MALLOC_CAP_8BIT);
    if (clean == NULL) {
        return false;
    }
    bool ok = true;
    size_t jpg_len = 0;
    photo_res_t got = pic ? get_photo(photo, &jpg_len) : PHOTO_OK;
    s_photo_taken = s_photo_taken || pic;
    if (isoms_clean_text(t, clean, (int)size) == 0 && !pic) {
        send_text(chat_id, msg_id,
                  "Isoms flights carry words and photos, no stickers, videos or emoji, and "
                  "no photos sent as a file. This one stayed at the gate.");
    } else if (got == PHOTO_OK && isoms_add(name, clean, (int64_t)date->valuedouble,
                                            minutes * 60, update_id, chat_id, msg_id,
                                            jpg_len) != ISOMS_FAILED) {
        s_photo_fails = 0;
    } else {
        ESP_LOGE(TAG, "could not store a message, leaving it with Telegram");
        ok = false;
        /* a photo that never works must not hold up what comes after it */
        if (pic && (got == PHOTO_BAD || ++s_photo_fails >= PHOTO_TRIES)) {
            s_photo_fails = 0;
            send_text(chat_id, msg_id,
                      "This photo did not make it on board. Please send it once more.");
            ok = true;
        }
    }
    if (jpg_len > 0) {
        unlink(ISOMS_PHOTO_NEW);   /* still there when it could not be stored */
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
        bool stored = true, later = false;
        s_photo_taken = false;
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
            if (s_photo_taken) {
                later = true;           /* the planes are waiting */
                break;
            }
        }
        if (later) {
            next = 0;
        } else if (stored && cJSON_GetArraySize(res) >= s_batch) {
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
                 isoms_flight_number(r->f.no));
    } else {
        snprintf(msg, sizeof(msg), "Isoms Flight %u has departed. Lands in %d min.",
                 isoms_flight_number(r->f.no), ((left < 0 ? (int)r->f.dur_s : left) + 59) / 60);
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
