// SPDX-License-Identifier: Apache-2.0
//
// Dolby Vision: runs LG's library, which does the maths for the display hardware. It waits on /dev/video240 until the composer
// calls the picture a Dolby one (Hdr.cpp) and then writes tables for the panel, with /vendor/etc/dolby.txt as its panel file.
//
// The library is 32 bit and made for webOS, so it comes with webOS' own C library and this program is linked against that, see
// build.sh. The functions here with names of the C library are used by LG's library instead of the real ones: it only gets to the
// devices it needs for this.
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define PANEL_FILE "/vendor/etc/dolby.txt"

void* KADP_HDR_DOLBY_event_Monitor(void*);

// LG's additions to V4L2, linux/v4l2-ext/
#define DOLBY (V4L2_CID_USER_BASE + 0x3300)
#define DOLBY_FILE (DOLBY + 0)
#define DOLBY_MODE (DOLBY + 1)
#define DOLBY_CONTENT (DOLBY + 7)
struct pq_data { unsigned version, length; unsigned char window; union { void* data; unsigned long long size; } __attribute__((aligned(8))); };
struct panel_file { unsigned type; char path[255]; };
struct mode { unsigned on, mode; };
_Static_assert(sizeof(struct pq_data) == 24 && sizeof(struct panel_file) == 260, "layout");

static int metadata = -1, picture = -1;     // /dev/video240, only one program may open it, and /dev/video50

static int openIt(const char* path, int flags, int mode) {
    const char* real = path;
    int* keep = NULL;
    if (!strcmp(path, "/dev/video240")) keep = &metadata;
    else if (!strcmp(path, "/dev/video50")) keep = &picture;
    else if (!strcmp(path, "/dev/video40")) real = "/dev/null";     // the panel's brightness, webOS refuses that too
    else if (!strncmp(path, "/dev/", 5) && strcmp(path, "/dev/video30") && strcmp(path, "/dev/hma") && strcmp(path, "/dev/null")) {
        fprintf(stderr, "o20n-dolby: not opened: %s\n", path);
        errno = ENODEV;
        return -1;
    }
    const int fd = syscall(SYS_openat, AT_FDCWD, real, flags | O_CLOEXEC, mode);
    if (fd < 0) fprintf(stderr, "o20n-dolby: %s: %m\n", path);
    else if (keep) *keep = fd;
    return fd;
}

int open(const char* path, int flags, ...) {
    va_list a;
    va_start(a, flags);
    const int mode = flags & O_CREAT ? va_arg(a, int) : 0;
    va_end(a);
    return openIt(path, flags, mode);
}

int open64(const char* path, int flags, ...) {
    va_list a;
    va_start(a, flags);
    const int mode = flags & O_CREAT ? va_arg(a, int) : 0;
    va_end(a);
    return openIt(path, flags | O_LARGEFILE, mode);
}

int ioctl(int fd, unsigned long request, ...) {
    va_list a;
    va_start(a, request);
    void* arg = va_arg(a, void*);
    va_end(a);
    if (fd == picture && fd >= 0) {
        const struct v4l2_ext_controls* c = arg;
        if (request != VIDIOC_S_EXT_CTRLS || c->count != 1 || c->controls->id != DOLBY_CONTENT) {
            errno = EPERM;
            return -1;
        }
    }
    return syscall(SYS_ioctl, fd, request, arg);
}

int system(const char* command) {
    fprintf(stderr, "o20n-dolby: not run: %s\n", command ? command : "");
    return -1;
}

// Named semaphores need /dev/shm, which Android doesn't have. Only this program uses them.
static struct { char name[32]; sem_t sem; int used; } sems[8];
static sem_t* named(const char* name, int make, unsigned value) {
    int empty = -1;
    for (int i = 0; i < 8; i++) {
        if (sems[i].used && !strcmp(sems[i].name, name)) return &sems[i].sem;
        if (!sems[i].used && empty < 0) empty = i;
    }
    if (!make || empty < 0 || strlen(name) >= sizeof(sems[0].name)) {
        errno = make ? ENFILE : ENOENT;
        return SEM_FAILED;
    }
    strcpy(sems[empty].name, name);
    sem_init(&sems[empty].sem, 0, value);
    sems[empty].used = 1;
    return &sems[empty].sem;
}
sem_t* sem_open(const char* name, int flags, ...) {
    va_list a;
    va_start(a, flags);
    unsigned value = 0;
    if (flags & O_CREAT) {
        va_arg(a, unsigned);
        value = va_arg(a, unsigned);
    }
    va_end(a);
    return named(name, flags & O_CREAT, value);
}
int sem_close(sem_t* s) { return 0; }
int sem_unlink(const char* name) {
    for (int i = 0; i < 8; i++)
        if (sems[i].used && !strcmp(sems[i].name, name)) return sems[i].used = 0;
    errno = ENOENT;
    return -1;
}

unsigned lx_chip_rev(void) { return 0x24b0; }   // O20 B0

// 0 is an error, 4 is said for every picture
int KADP_LOGM_WriteLog(int fd, int level, const char* function, int line, const char* format, ...) {
    static int said;
    if (level > 2 || (level && said > 400)) return 0;
    if (__sync_fetch_and_add(&said, 1) > 2000) return 0;
    char text[300];
    va_list a;
    va_start(a, format);
    vsnprintf(text, sizeof(text), format, a);
    va_end(a);
    text[strcspn(text, "\r\n")] = 0;
    fprintf(stderr, "o20n-dolby: %s:%d %s\n", function ? function : "", line, text);
    return 0;
}

static int tell(unsigned id, void* data, unsigned size) {
    struct pq_data d;
    memset(&d, 0, sizeof(d));
    d.length = size;
    d.data = data;
    struct v4l2_ext_control c;
    memset(&c, 0, sizeof(c));
    c.id = id;
    c.size = sizeof(d);
    c.string = (char*)&d;
    struct v4l2_ext_controls all;
    memset(&all, 0, sizeof(all));
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    const int r = syscall(SYS_ioctl, metadata, VIDIOC_S_EXT_CTRLS, &all);
    if (r) fprintf(stderr, "o20n-dolby: control 0x%x: %d %s\n", id, r, r < 0 ? strerror(errno) : "");
    return r;
}

int main(int argc, char** argv) {
    static struct panel_file file = {0, PANEL_FILE};
    static struct mode bright = {1, 1};     // Cinema Home, what webOS starts with
    if (argc > 1 && !strcmp(argv[1], "0")) return 0;    // switched off
    if (access(PANEL_FILE, R_OK)) {
        fprintf(stderr, "o20n-dolby: %s: %m\n", PANEL_FILE);
        return 1;
    }
    KADP_HDR_DOLBY_event_Monitor(NULL);     // starts its threads and comes back
    if (metadata < 0) return 1;
    // now it listens, so it hears these two
    if (tell(DOLBY_FILE, &file, sizeof(file)) || tell(DOLBY_MODE, &bright, sizeof(bright))) return 1;
    fprintf(stderr, "o20n-dolby: ready\n");
    for (;;) pause();
}
