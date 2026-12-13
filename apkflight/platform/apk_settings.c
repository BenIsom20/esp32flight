/* Settings-change signal: the settings screen bumps a generation counter
 * on save, and the flight task re-applies location/radius live on the next
 * poll - no process restart, unlike the ESP32. */

#ifdef __ANDROID__
void android_restart(void);

void apk_restart(void)
{
    android_restart();
}
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Start over with the same arguments, as the board does after a save. */
void apk_restart(void)
{
    static char line[512];
    static char *argv[32];
    int argc = 0;
    size_t len = 0;
    FILE *f = fopen("/proc/self/cmdline", "rb");
    if (f != NULL) {
        len = fread(line, 1, sizeof(line) - 1, f);
        fclose(f);
    }
    for (size_t i = 0; i < len && argc < 31; i += strlen(line + i) + 1) {
        argv[argc++] = line + i;
    }
    for (int fd = 3; fd < 1024; fd++) {
        close(fd);   /* or the web panel's port stays taken */
    }
    if (argc > 0) {
        execv("/proc/self/exe", argv);
    }
    exit(0);
}
#endif

static volatile unsigned s_generation;

void apk_settings_touch(void)
{
    s_generation++;
}

unsigned apk_settings_gen(void)
{
    return s_generation;
}
