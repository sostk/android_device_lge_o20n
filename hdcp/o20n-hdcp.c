// SPDX-License-Identifier: Apache-2.0
//
// Copy protection of the HDMI inputs (HDCP): LG's library takes the TV's own keys out of the TV's secure store and this program hands
// them to the HDMI driver, like webOS does when it starts. The keys are never printed or saved and are wiped before the program ends.
//
//   o20n-hdcp check   only says whether the store gives them, the HDMI driver isn't touched
//   o20n-hdcp load    gives them to the driver
//
// The library can also write and erase the store. So the functions here with names of the C library are used by it instead of the
// real ones: of the TV's flash it gets one partition, to read, and nothing else.
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

int LGSOC_NC_DRM_GetSecureData(char* name, unsigned char* data, unsigned* length);
int LGSOC_NC_DRM_IsSecureDataExist(char* name);

// the PC's newer C library renames these two, webOS' doesn't know the new names
extern long oldStrtol(const char*, char**, int) __asm__("strtol");
extern int oldSscanf(const char*, const char*, ...) __asm__("sscanf");

#ifndef PARTINFO
#define PARTINFO "/proc/partinfo"
#define PORTS "/dev/video12"
#endif
#ifndef CMDLINE
#define CMDLINE "/proc/cmdline"
#endif
#ifndef TA_FOLDER
#define TA_FOLDER "/vendor/lib/o20n-hdcp"
#endif
#define HDCP_KEY (V4L2_CID_USER_BASE + 0x500b)
#define HPD (V4L2_CTRL_CLASS_USER + 0x900 + 0x5000 + 9)
struct hdcp_key { unsigned port, version, size, gap; void* data; unsigned high; } __attribute__((aligned(8)));
_Static_assert(sizeof(struct hdcp_key) == 24 && __builtin_offsetof(struct hdcp_key, data) == 16, "layout");

static int said;
static void say(const char* format, ...) {
    va_list a;
    if (__sync_fetch_and_add(&said, 1) > 300) return;
    fputs("o20n-hdcp: ", stderr);
    va_start(a, format);
    vfprintf(stderr, format, a);
    va_end(a);
    fputc('\n', stderr);
}

static int raw(const char* path, int flags) { return syscall(SYS_openat, AT_FDCWD, path, flags | O_CLOEXEC, 0); }

// The number in "/dev/mmcblk0p<number>", 0: something else of the flash (all of it, boot, RPMB), -1: not the flash
static int partition(const char* path) {
    const char* p = strstr(path, "mmcblk");
    if (!p) return -1;
    char* end;
    if (strncmp(p, "mmcblk0p", 8) || p[8] < '1' || p[8] > '9') return 0;
    const long n = oldStrtol(p + 8, &end, 10);
    return *end || n > 99 ? 0 : n;
}

// Is it the secure store? LG's table has a line for each partition
static int isStore(int number) {
    static char table[16384];
    int fd = raw(PARTINFO, O_RDONLY), n = 0, r, found = 0;
    if (fd < 0) return 0;
    while (n < (int)sizeof(table) - 1 && (r = syscall(SYS_read, fd, table + n, sizeof(table) - 1 - n)) > 0) n += r;
    syscall(SYS_close, fd);
    table[n] = 0;
    for (char *save, *line = strtok_r(table, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        // part27: <start> <size> "name". There is a second store, "wossestore": that isn't the one
        int at = 0;
        char name[33] = "";
        if (oldSscanf(line, " part%d: %*x %*x \"%32[^\"]\"", &at, name) == 2 && at == number && !strcmp(name, "sestore")) found++;
    }
    return found == 1;
}

static int refuse(const char* path, const char* why) {
    say("not opened: %s (%s)", path, why);
    errno = EACCES;
    return -1;
}

static int openIt(const char* path, int flags) {
    if (!strcmp(path, "/tmp/kadp_logm.log")) return errno = EACCES, -1;    // asked for again and again
    const int part = partition(path);
    if (part >= 0) {
        if (!part || !isStore(part)) return refuse(path, "not the secure store");
        if ((flags & O_ACCMODE) != O_RDONLY) say("%s: only to read", path);
        char real[40];
        snprintf(real, sizeof(real), "/dev/block/mmcblk0p%d", part);
        const int fd = raw(real, O_RDONLY);
        if (fd < 0) say("%s: %m", real);
        return fd;
    }
    // LG's programs for the secure world, signed by LG. Android has no /usr
    char moved[96];
    const char* ta = !strncmp(path, "/usr/lib/lguta/", 15) ? path + 15 : NULL;
    if (ta && !strchr(ta, '/') && strlen(ta) < 32) {
        snprintf(moved, sizeof(moved), "%s/%s", TA_FOLDER, ta);
        if ((flags & O_ACCMODE) != O_RDONLY) return refuse(path, "writing");
        const int fd = raw(moved, O_RDONLY);
        say("%s: %s", moved, fd < 0 ? strerror(errno) : "open");
        return fd;
    }
    const int device = !strcmp(path, "/dev/lg/se0") || !strcmp(path, "/dev/hma") || !strcmp(path, "/dev/null");
    if (!device) {
        if ((flags & O_ACCMODE) != O_RDONLY || flags & (O_CREAT | O_TRUNC)) return refuse(path, "writing");
        if (strncmp(path, "/proc/", 6) && strncmp(path, "/var/lguta/", 11)) return refuse(path, "not needed");
    }
    // Android has the drivers' files in /dev itself
    const int fd = raw(!strncmp(path, "/dev/lg/", 8) ? "/dev/se0" : path, device ? flags & ~(O_CREAT | O_TRUNC) : O_RDONLY);
    if (fd < 0) say("%s: %m", path);
    return fd;
}

int open(const char* path, int flags, ...) { return openIt(path, flags); }
int open64(const char* path, int flags, ...) { return openIt(path, flags | O_LARGEFILE); }
FILE* fopen(const char* path, const char* mode) {
    if (!strcmp(path, "/tmp/kadp_logm.log")) return errno = EACCES, NULL;
    if (strpbrk(mode, "wa+")) return refuse(path, "writing"), NULL;
    const int fd = openIt(path, O_RDONLY);
    return fd < 0 ? NULL : fdopen(fd, "r");
}
FILE* fopen64(const char* path, const char* mode) { return fopen(path, mode); }
int shm_open(const char* name, int flags, mode_t mode) { return refuse(name, "shared memory"); }
int unlink(const char* path) { return refuse(path, "delete"); }
int system(const char* command) { return refuse(command ? command : "", "run"); }
pid_t fork(void) { return refuse("", "fork"); }
int kill(pid_t p, int s) { return refuse("", "kill"); }
int socket(int d, int t, int p) { return refuse("", "socket"); }

int ioctl(int fd, unsigned long request, ...) {
    va_list a;
    va_start(a, request);
    void* arg = va_arg(a, void*);
    va_end(a);
    if (_IOC_TYPE(request) == 0xb3) {    // straight to the flash chip: RPMB, erase
        errno = EPERM;
        return refuse("", "flash command");
    }
    return syscall(SYS_ioctl, fd, request, arg);
}

// Semaphores between programs: Android's kernel doesn't have them, and only this program uses the store
int semget(key_t key, int n, int flags) { return 0; }
int semctl(int id, int n, int command, ...) { return command == GETVAL ? 1 : 0; }
int semop(int id, struct sembuf* op, size_t n) { return 0; }
sem_t* sem_open(const char* name, int flags, ...) {
    sem_t* s = calloc(1, sizeof(*s));
    if (s) sem_init(s, 0, 1);
    return s ? s : SEM_FAILED;
}
int sem_close(sem_t* s) { return 0; }
int sem_unlink(const char* name) { return 0; }

// The same with memory between programs: it is empty at the start, like after webOS starts
static struct { key_t key; size_t size; void* at; } shared[32];
int shmget(key_t key, size_t size, int flags) {
    for (int i = 0; i < 32; i++) {
        if (shared[i].at && shared[i].key == key && key != IPC_PRIVATE) return i;
        if (shared[i].at) continue;
        shared[i].at = calloc(1, size + 4096);
        shared[i].key = key;
        shared[i].size = size;
        return shared[i].at ? i : -1;
    }
    errno = ENOSPC;
    return -1;
}
void* shmat(int id, const void* where, int flags) { return id < 0 || id >= 32 || !shared[id].at ? (void*)-1 : shared[id].at; }
int shmdt(const void* at) { return 0; }
int shmctl(int id, int command, struct shmid_ds* b) {
    if (command == IPC_STAT && b && id >= 0 && id < 32) {
        memset(b, 0, sizeof(*b));
        b->shm_segsz = shared[id].size;
        b->shm_nattch = 1;
    }
    return 0;
}

unsigned lx_chip_rev(void) { return 0x24b0; }    // O20 B0

// webOS has started the secure world before kexec, and it still runs. LG's library would load its programs and send "initialise" a
// second time, which never ends (run 97). The library calls these through its table, so ours come first. The third is about the
// flash chip's protected area (RPMB): never from here
int load_all_user_ta(void* memory, unsigned address) { say("joins the secure world that webOS started\n"); return 0; }
int _SE_TZ020(void* memory) { return 0; }
int _SE_RB000(void) { return 0; }

int KADP_LOGM_WriteLog(int fd, int level, const char* function, int line, const char* format, ...) {
    // only where, not the text: it could have something of the store in it
    if (level <= 1) say("%s:%d", function ? function : "", line);
    return 0;
}

static void wipe(void* data, size_t n) {
    volatile unsigned char* p = data;
    while (n--) *p++ = 0;
}

static int hand(int fd, unsigned version, void* data, unsigned size) {
    struct hdcp_key key = {.port = 1, .version = version, .size = size, .data = data};    // for all ports, whatever is said here
    struct v4l2_ext_control c = {.id = HDCP_KEY, .size = sizeof(key)};
    struct v4l2_ext_controls all = {.count = 1, .controls = &c};
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    c.string = (char*)&key;
    const int r = syscall(SYS_ioctl, fd, VIDIOC_S_EXT_CTRLS, &all);
    if (r) say("HDMI driver: %d %s", r, r < 0 ? strerror(errno) : "");
    return r == 0;
}

// The driver only writes the keys into a port when the port starts, so every device has to connect again
static void reconnect(int fd) {
    for (unsigned port = 1; port <= 4; port++) {
        struct { unsigned port, state; } hpd = {port, 2 /* restart */};
        struct v4l2_ext_control c = {.id = HPD, .size = sizeof(hpd)};
        struct v4l2_ext_controls all = {.count = 1, .controls = &c};
        all.ctrl_class = V4L2_CTRL_CLASS_USER;
        c.string = (char*)&hpd;
        if (syscall(SYS_ioctl, fd, VIDIOC_S_EXT_CTRLS, &all)) say("HDMI port %u doesn't connect again: %m", port);
    }
}

// androidboot.o20n.hdcp= when Android is started. 0: nothing happens here, 1.4: only the old kind
static int option(const char* value) {
    static char line[8192];
    const int fd = raw(CMDLINE, O_RDONLY);
    int n = 0, r;
    if (fd < 0) return 0;
    while (n < (int)sizeof(line) - 1 && (r = syscall(SYS_read, fd, line + n, sizeof(line) - 1 - n)) > 0) n += r;
    syscall(SYS_close, fd);
    const char* at = strstr(line, "androidboot.o20n.hdcp=");
    return at && !strncmp(at + 22, value, strlen(value));
}

int main(int count, char** args) {
    static unsigned char data[16384];
    static const struct { const char* name; const char* what; unsigned version, size; } kinds[] = {
        {"HDCP_KEY", "HDCP 1.4", 0, 314}, {"HDCP22_HDMI_KEY", "HDCP 2.x", 1, 11380},
    };
    const int load = count == 2 && !strcmp(args[1], "load");
    int good = 0, fd = -1;
    if (!load && (count != 2 || strcmp(args[1], "check"))) return 2;
    if (load && option("0")) return say("switched off"), 0;
    if (load && (fd = raw(PORTS, O_RDWR)) < 0) {
        say("%s: %m", PORTS);
        return 1;
    }
    // LG's linux_hld_module.ko must be in the kernel for 2.x, the driver starts it with the key
    const int all = load && option("1.4") ? 1 : 2;
    for (int i = 0; i < all; i++) {
        char name[20];
        strcpy(name, kinds[i].name);
        unsigned size = kinds[i].size;
        const int missing = LGSOC_NC_DRM_IsSecureDataExist(name);
        const int r = missing ? -1 : LGSOC_NC_DRM_GetSecureData(name, data, &size);
        unsigned from = 6, n = 288;    // LG's header, then the keys
        if (kinds[i].version) {
            from = 24;
            memcpy(&n, data + 20, 4);
        }
        int some = 0;
        for (unsigned k = 0; k < sizeof(data); k++) some |= data[k];
        const int ok = !r && some && size <= kinds[i].size && n && n <= size && from + n <= size;
        say("%s: %s", kinds[i].what, missing ? "not in the store" : r ? "the store doesn't give it" : ok ? "the store gives it" : "wrong size");
        if (ok && (!load || hand(fd, kinds[i].version, data + from, n))) good++;
        wipe(data, sizeof(data));
    }
    if (load && good) reconnect(fd);
    say("%d of %d %s", good, all, load ? "in the driver" : "there");
    return good ? 0 : 1;
}
