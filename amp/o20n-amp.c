/*
 * Switches the C1's speaker amplifiers on, off and quiet. They sit on I2C bus 0, on webOS audiooutputd does this.
 *   o20n-amp start|mute|unmute...   start leaves them quiet, unmute lets the sound out, "start unmute" does both
 *   o20n-amp check                  only reads the settings file
 * The whole file is checked before the first byte goes out. If an amplifier doesn't answer, both are held in reset, that is silent.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SETTINGS "/vendor/etc/speakers.txt"
#define BUS "/dev/i2c-0"
#define GPIO "/sys/class/gpio/gpio23" /* reset of both amplifiers, 0 is reset */
#define MAX_STEPS 1024
#define TRIES 3

enum { START, MUTE, UNMUTE, PARTS };
static const char *const part_name[PARTS] = {"start", "mute", "unmute"};

struct step {
    enum { RESET, WAIT, WRITE } what;
    unsigned value; /* RESET, WAIT */
    __u8 addr, len, data[5];
};
static struct step steps[PARTS][MAX_STEPS];
static int count[PARTS];

static int hex(const char* s, __u8* out, int max) {
    int n = strlen(s) / 2;
    if (!n || strlen(s) % 2 || n > max || strspn(s, "0123456789abcdef") != strlen(s)) return -1;
    for (int i = 0; i < n; i++) sscanf(s + 2 * i, "%2hhx", &out[i]);
    return n;
}

static int parse(const char* line, struct step* s) {
    char a[16], b[16], c[16], rest;
    __u8 reg;
    int n = sscanf(line, "%15s %15s %15s %c", a, b, c, &rest);
    if (n == 2 && !strcmp(a, "reset") && (!strcmp(b, "0") || !strcmp(b, "1"))) {
        s->what = RESET;
        s->value = b[0] - '0';
        return 0;
    }
    if (n == 2 && !strcmp(a, "wait") && strspn(b, "0123456789") == strlen(b)) {
        s->what = WAIT;
        s->value = atoi(b);
        return s->value > 0 && s->value <= 1000000 ? 0 : -1;
    }
    if (n != 3 || hex(a, &s->addr, 1) != 1 || (s->addr != 0x2a && s->addr != 0x2b) || hex(b, &reg, 1) != 1) return -1;
    s->what = WRITE;
    s->data[0] = reg;
    n = hex(c, s->data + 1, 4);
    s->len = n + 1;
    return n == 1 || n == 4 ? 0 : -1;
}

static int load(const char* file) {
    char line[256];
    int part = -1, nr = 0;
    FILE* f = fopen(file, "re");
    if (!f) {
        fprintf(stderr, "o20n-amp: %s: %s\n", file, strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof(line), f)) {
        nr++;
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        if (line[0] == '[') {
            char* end = strchr(line, ']');
            if (end) *end = 0;
            for (part = 0; part < PARTS && strcmp(line + 1, part_name[part]); part++) {}
            if (end && part < PARTS && !count[part]) continue;
        } else if (part >= 0 && count[part] < MAX_STEPS && !parse(line, &steps[part][count[part]])) {
            count[part]++;
            continue;
        }
        fprintf(stderr, "o20n-amp: %s line %d is wrong\n", file, nr);
        fclose(f);
        return -1;
    }
    int bad = ferror(f);
    fclose(f);
    for (part = 0; part < PARTS; part++) bad |= !count[part];
    /* a start that doesn't begin with a reset or stops halfway is a damaged file */
    bad = bad || steps[START][0].what != RESET || steps[START][0].value != 0;
    if (bad) fprintf(stderr, "o20n-amp: %s is not complete\n", file);
    return bad ? -1 : 0;
}

static int put(const char* file, const char* text) {
    int fd = open(file, O_WRONLY | O_CLOEXEC), ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text), e = errno;
    if (fd >= 0) close(fd);
    errno = e;
    return ok ? 0 : -1;
}

/* "low" and "high" make it an output without a moment of the wrong level */
static int reset_line(int high) {
    if (access(GPIO, F_OK)) put("/sys/class/gpio/export", "23");
    if (!put(GPIO "/direction", high ? "high" : "low")) return 0;
    fprintf(stderr, "o20n-amp: reset line: %s\n", strerror(errno));
    return -1;
}

static int send_step(int bus, struct step* s) {
    struct i2c_msg m = {.addr = s->addr, .len = s->len, .buf = s->data};
    struct i2c_rdwr_ioctl_data d = {.msgs = &m, .nmsgs = 1};
    for (int i = 0; i < TRIES; i++) {
        if (ioctl(bus, I2C_RDWR, &d) == 1) return 0;
        usleep(1000);
    }
    fprintf(stderr, "o20n-amp: amplifier %02x register %02x: %s\n", s->addr, s->data[0], strerror(errno));
    return -1;
}

static int run(int bus, int part) {
    for (int i = 0; i < count[part]; i++) {
        struct step* s = &steps[part][i];
        int ret = 0;
        if (s->what == RESET) ret = reset_line(s->value);
        if (s->what == WAIT) usleep(s->value);
        if (s->what == WRITE) ret = send_step(bus, s);
        if (ret) return -1;
    }
    return 0;
}

static int find_part(const char* name) {
    int part = 0;
    while (part < PARTS && strcmp(name, part_name[part])) part++;
    return part;
}

int main(int argc, char** argv) {
    int check = argc == 2 && !strcmp(argv[1], "check");
    if (argc < 2) goto usage;
    for (int i = 1; !check && i < argc; i++)
        if (find_part(argv[i]) == PARTS) goto usage;
    if (load(SETTINGS)) return 1;
    if (check) {
        printf("start %d, mute %d, unmute %d steps\n", count[START], count[MUTE], count[UNMUTE]);
        return 0;
    }
    int bus = open(BUS, O_RDWR | O_CLOEXEC);
    if (bus < 0) {
        fprintf(stderr, "o20n-amp: %s: %s\n", BUS, strerror(errno));
        return 1;
    }
    for (int i = 1; i < argc; i++) {
        int part = find_part(argv[i]);
        if (run(bus, part) || (part == START && run(bus, MUTE))) {
            fprintf(stderr, "o20n-amp: %s failed, amplifiers go to reset\n", part_name[part]);
            reset_line(0);
            return 1;
        }
    }
    return 0;
usage:
    fprintf(stderr, "o20n-amp start|mute|unmute|check\n");
    return 2;
}
