#pragma once

#include <stdbool.h>

/* Family messages from a Telegram bot. The bot token and the approved
 * senders come from the settings; nothing about them is in the source. */

/* Fetch new messages and send replies, when it is time to. Blocking, and
 * writes flash: call it from flight_task, between its other downloads. */
void telegram_poll(void);

/* One line about the connection for the settings screens. */
void telegram_status(char *out, int size);

/* How long messages fly, for each approved sender: 0 = they land at once.
 * Stored behind the name in the setting ("123456=Mom:5"), nothing there means
 * ISOMS_FLIGHT_S. Call these under the LVGL lock. */
#define TELEGRAM_MIN_MAX (24 * 60)
/* Name and minutes of approved sender i; false when there are no more. */
bool telegram_sender(int i, char *name, int size, int *minutes);
/* For messages from now on. The caller saves the settings. False: no room. */
bool telegram_set_minutes(int i, int minutes);
