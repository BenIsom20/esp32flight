#pragma once

/* Family messages from a Telegram bot. The bot token and the approved
 * senders come from the settings; nothing about them is in the source. */

/* Fetch new messages and send replies, when it is time to. Blocking, and
 * writes flash: call it from flight_task, between its other downloads. */
void telegram_poll(void);

/* One line about the connection for the settings screens. */
void telegram_status(char *out, int size);
