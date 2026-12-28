// SPDX-License-Identifier: Apache-2.0
// o20n-preload <list>: read what Android needs at its start in one go, in the order of the stick, while memory is still free.
// One line per piece: <offset KB> <length KB> <path>. Two readers, so the stick always has the next piece waiting.
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

struct piece { long off, len; char* path; };
static struct piece* p; static int n, next_; static long done;

static long avail_kb(void) {
    char l[128]; long v = 0; FILE* f = fopen("/proc/meminfo", "re");
    if (!f) return 0;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "MemFree: %ld", &v) == 1) break;
    fclose(f); return v;
}
static void* reader(void* a) {
    (void)a; int i;
    while ((i = __sync_fetch_and_add(&next_, 1)) < n) {
        if (i % 32 == 0 && avail_kb() < 300 * 1024) break;     // never take memory that Android already needs
        int fd = open(p[i].path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) continue;
        for (long o = 0; o < p[i].len; o += 128) {
            long l = p[i].len - o < 128 ? p[i].len - o : 128;
            if (readahead(fd, (p[i].off + o) * 1024, l * 1024)) break;
            __sync_fetch_and_add(&done, l);
        }
        close(fd);
    }
    return NULL;
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    FILE* f = fopen(argv[1], "re"); if (!f) { perror(argv[1]); return 1; }
    char* l = NULL; size_t c = 0; ssize_t k; int cap = 0;
    while ((k = getline(&l, &c, f)) > 0) {
        if (l[k - 1] == '\n') l[k - 1] = 0;
        long o, s; int at = 0;
        if (sscanf(l, "%ld %ld %n", &o, &s, &at) < 2 || !at || l[at] != '/') continue;
        if (n == cap) { cap = cap ? cap * 2 : 1024; p = realloc(p, cap * sizeof *p); if (!p) return 1; }
        p[n++] = (struct piece){o, s, strdup(l + at)};
    }
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    pthread_t t; int two = !pthread_create(&t, NULL, reader, NULL); reader(NULL); if (two) pthread_join(t, NULL);
    clock_gettime(CLOCK_MONOTONIC, &b);
    char m[160]; int z = snprintf(m, sizeof m, "o20n-preload: %d of %d pieces, %ld MB in %ld ms\n", next_ < n ? next_ : n, n, done / 1024,
        (long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000));
    int kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC); if (kfd >= 0) { (void)!write(kfd, m, z); close(kfd); }
    fputs(m, stdout); return 0;
}
