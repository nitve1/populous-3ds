// Tests on a real console without installing: port3ds/run3ds.sh sends the 3dsx to the Homebrew Launcher (3dslink) with the test
// script as arguments. When the game ends it waits for the PC and hands over the log and the pictures of the screens.
#include <3ds.h>
#include <3ds/3dslink.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#define DIR3 "/3ds/populous"
static int local(void) { static int k = -1; if (k < 0) k = access(DIR3 "/nettest.txt", F_OK) == 0; return k; }      // to try all this in an emulator
int net_test(void) { return __3dslink_host.s_addr != 0 || local(); }
void log_memory(const char *p[2], size_t n[2]);
// The pictures wait in memory: writing one to the card holds a real console up for 12 seconds
static struct { char name[24]; int w; void *p; } shot[90]; static int nshot;
int net_shot(const char *name, unsigned long ms, const void *p, int w) {
    if (!net_test()) return 0;
    static unsigned long before; static unsigned small;
    uint32_t heap_left(void); if (heap_left() < 5u << 20) return 1;      // the game goes first
    if (name[0] == 's') { int close = ms - before < 200; if (ms - before > 1500) small = 0; before = ms;
        if (close && small < 24) {                            // a burst: every other pixel of every other row, to catch what flickers
            if (nshot >= 90 || !(shot[nshot].p = malloc((size_t)w * 120))) return 1;
            const uint16_t *f = p; uint16_t *o = shot[nshot].p; for (int x = 0; x < w; x += 2) for (int y = 0; y < 240; y += 2) *o++ = f[x * 240 + y];
            snprintf(shot[nshot].name, sizeof shot[0].name, "%s_%06lu.half", name, ms); shot[nshot++].w = w; small++; return 1;
        }
        if (close) return 1;
    }
    static size_t sum; static int bots; if (sum + (size_t)w * 480 > (local() ? 6000000 : 3000000) || (name[0] == 'b' && !local() && bots++ % 5)) return 1;      // the missions need the memory too
    sum += (size_t)w * 480;
    if (nshot < 90 && (shot[nshot].p = malloc((size_t)w * 480))) { memcpy(shot[nshot].p, p, (size_t)w * 480); snprintf(shot[nshot].name, sizeof shot[0].name, "%s_%06lu.raw", name, ms); shot[nshot++].w = w; }
    return 1;
}
static int put(int s, const void *p, size_t n) { const char *c = p; while (n) { ssize_t k = send(s, c, n > 16384 ? 16384 : n, 0); if (k <= 0) return 0; c += k; n -= (size_t)k; } return 1; }
// at_start: only the log of the game before, for a second or three; if leaving that one went wrong nothing else brings it to the PC
static void results(int at_start) {
    if (!net_test()) return;
    u32 *mem = memalign(0x1000, 0x40000); Result r = mem ? socInit(mem, 0x40000) : -1; fprintf(stderr, "[net] %d pictures, soc %lx, address %lx\n", nshot, (unsigned long)r, (unsigned long)gethostid()); if (R_FAILED(r)) return;
    int l = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(5001)}; a.sin_addr.s_addr = gethostid();
    if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1)) { fprintf(stderr, "[net] no socket: %d\n", errno); socExit(); return; }
    fcntl(l, F_SETFL, fcntl(l, F_GETFL, 0) | O_NONBLOCK);
    int s = -1; for (int i = 0; i < (at_start ? 30 : 80) && s < 0; i++) { s = accept(l, NULL, NULL); if (s < 0) svcSleepThread(100000000); }
    if (s >= 0) {
        struct sockaddr_in from; socklen_t fl = sizeof from;
        if (!getpeername(s, (struct sockaddr *)&from, &fl) && (local() || from.sin_addr.s_addr == __3dslink_host.s_addr)) {     // only the PC that sent the game
            fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
            char b[64]; const char *q[2]; size_t n[2]; log_memory(q, n);
            int ok = at_start || (put(s, b, (size_t)snprintf(b, sizeof b, "log.txt 0 %lu\n", (unsigned long)(n[0] + n[1]))) && put(s, q[0], n[0]) && put(s, q[1], n[1]));
            for (int i = 0; i < nshot && ok; i++) { size_t z = (size_t)shot[i].w * (strstr(shot[i].name, ".half") ? 120 : 480); ok = put(s, b, (size_t)snprintf(b, sizeof b, "%s %d %lu\n", shot[i].name, shot[i].w, (unsigned long)z)) && put(s, shot[i].p, z); }
            FILE *f = ok ? fopen(DIR3 "/log_before.txt", "rb") : NULL;      // the end of the game before: how far leaving it got
            if (f) {
                fseek(f, 0, SEEK_END); long k = ftell(f); if (k > 65536) k = 65536; fseek(f, -k, SEEK_END); static char t[4096];
                if (k > 0 && put(s, b, (size_t)snprintf(b, sizeof b, at_start ? "log_last.txt 0 %ld\n" : "log_before.txt 0 %ld\n", k))) while (k > 0) { size_t g = fread(t, 1, sizeof t, f); if (!g || !put(s, t, g)) break; k -= (long)g; }
                fclose(f);
            }
        }
        close(s);
    }
    fprintf(stderr, "[net] %s\n", s >= 0 ? "sent" : "nobody came"); close(l); socExit();
}
void net_results(void) { results(0); }      // never at the start: on 2026-12-26 a real console stayed black right after that
