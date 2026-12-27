// The movies: 5598d0(file, window, parameters), the player inside the game, replaced. runtime/tgq.c decodes, a thread reads
// ahead, the Y2R chip turns the picture into RGB and the GPU stretches it over the whole top screen. Time comes from the
// sound; every picture is complete by itself, so when the CPU is late a picture is left out before it is decoded.
#include <3ds.h>
#include <citro2d.h>
#include <malloc.h>
#include <unistd.h>
#include "../runtime/rt.h"
#include "../runtime/tgq.h"
int snd_take(void); void snd_give(int v); int plat_skip(void); void plat_movie(int begin); void plat_movie_shot(void); extern volatile int g_quit;
const char *path_map(const char *w, char *out, size_t n);

#define RING (768 * 1024u)
#define NQ 6              // pictures of 320 pixels waiting; half as many of 640
#define PIC (320 * 352 * 3 / 2)
#define PACK (48 * 1024)
#define NW 10
#define PCM 1024
static struct { FILE *f; uint8_t *mem; volatile uint32_t in, out; volatile int eof, stop; } rd;   // in, out: bytes ever written and taken
static void reader(void *arg) {
    (void)arg;
    while (!rd.stop && !rd.eof) {
        while (g_quit) svcSleepThread(1000000000);
        uint32_t at = rd.in % RING, n = RING - (rd.in - rd.out); if (n > RING - at) n = RING - at;
        if (n < 32768 && n != RING - at) { svcSleepThread(4000000); continue; }
        if (!n) { svcSleepThread(4000000); continue; }
        if (n > 65536) n = 65536;
        size_t k = fread(rd.mem + at, 1, n, rd.f); __dmb(); rd.in += (uint32_t)k; if (k < n) rd.eof = 1;
    }
}
static void take(uint32_t skip, void *to, uint32_t n) {   // copies from the ring without moving on
    uint32_t at = (rd.out + skip) % RING, a = RING - at < n ? RING - at : n;
    memcpy(to, rd.mem + at, a); memcpy((uint8_t *)to + a, rd.mem, n - a);
}

// Pictures on their way: the main thread fills in packed ones, two workers (one on each core) decode the oldest first
enum { EMPTY, PACKED, BUSY, READY, LOST };
static struct { volatile int st; int n, len; uint8_t *pack, *yuv; } q[NQ];
static LightLock q_lk; static LightSemaphore q_sem; static volatile int q_first, q_count, q_size, q_stop; static int pw, ph;
static struct { uint32_t us, max, n; } work[2];
static void decoder(void *arg) {
    int me = (int)(intptr_t)arg; static TgqState state[2]; TgqState *S = &state[me];
    while (!q_stop) {
        LightSemaphore_Acquire(&q_sem, 1); int k = -1;
        LightLock_Lock(&q_lk);
        for (int i = 0; i < q_count && k < 0; i++) { int j = (q_first + i) % q_size; if (q[j].st == PACKED) { k = j; q[j].st = BUSY; } }
        LightLock_Unlock(&q_lk);
        if (k < 0) continue;
        uint64_t a = svcGetSystemTick(); uint8_t *y = q[k].yuv;
        int ok = tgq_picture(S, q[k].pack, q[k].len, y, y + pw * ph, y + pw * ph * 5 / 4, pw);
        uint32_t us = (uint32_t)((svcGetSystemTick() - a) / 268); work[me].us += us; work[me].n++; if (us > work[me].max) work[me].max = us;
        __dmb(); q[k].st = ok ? READY : LOST;
    }
}

static float limit_s; static uint32_t skip_pics; static FILE *raw;   // tests: stop after so many seconds; what the DSP was given
static double now_s(void) { return (double)svcGetSystemTick() / 268111856.0; }
static int play(const char *path, int track, int volume) {
    int ok = 0, w = 0, h = 0, tw = 1024; memset(&rd, 0, sizeof rd);
    rd.f = fopen(path, "rb"); if (!rd.f) { fprintf(stderr, "[movie] no file %s\n", path); return 0; }
    setvbuf(rd.f, NULL, _IONBF, 0);
    int skipped = 0; uint32_t sh[2], pos = 0, pics = skip_pics;      // tests: from the middle of the film
    while (pics && fread(sh, 1, 8, rd.f) == 8 && sh[1] >= 8) { if (!memcmp(sh, "SCHl", 4)) skipped++; if (!memcmp(sh, "pIQT", 4) && !--pics) break; pos += sh[1]; fseek(rd.f, (long)pos, SEEK_SET); }
    if (skip_pics) fseek(rd.f, (long)pos, SEEK_SET);
    rd.mem = malloc(RING);
    uint8_t *yuv = linearMemAlign(NQ * PIC, 128), *chunk = memalign(32, NQ * PACK), *comp = malloc(256 * 1024); int16_t *pcm = linearAlloc(NW * PCM * 4);
    C3D_Tex tex; Handle done = 0; int have_tex = 0, c3 = 0, y2 = 0;
    // sound still packed waits in comp: 256 chunks of at most 1024 bytes
    static uint16_t clen[256]; uint32_t cin = 0, cout = 0;
    if (!rd.mem || !chunk || !comp || !pcm || !yuv) { fprintf(stderr, "[movie] not enough memory, linear %lu KB free\n", (unsigned long)linearSpaceFree() >> 10); goto out; }
    plat_movie(1);
#ifdef POPTB_D3D
    { extern int g_film; void gpu_suspend(void); if (!g_film) gpu_suspend(); }
#endif
    c3 = C3D_Init(0x10000); if (!c3 || !C2D_Init(16)) { fprintf(stderr, "[movie] no GPU\n"); goto out; }
    C2D_Prepare();
    C3D_RenderTarget *top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
    if (!top) { fprintf(stderr, "[movie] no VRAM\n"); C2D_Fini(); goto out; }
    C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    have_tex = C3D_TexInit(&tex, 1024, 512, GPU_RGB565); y2 = R_SUCCEEDED(y2rInit());
    if (!have_tex || !y2) { fprintf(stderr, "[movie] texture %d, Y2R %d\n", have_tex, y2); goto gpu_out; }
    memset(tex.data, 0, tex.size); GSPGPU_FlushDataCache(tex.data, tex.size); C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
    Y2RU_SetTransferEndInterrupt(true); Y2RU_GetTransferEndEvent(&done);

    int ch = snd_take(), snd = ch >= 0; static ndspWaveBuf wb[NW]; int wi = 0; uint32_t played = 0; memset(wb, 0, sizeof wb);
    if (snd) {
        ndspChnReset(ch); ndspChnSetInterp(ch, NDSP_INTERP_POLYPHASE); ndspChnSetRate(ch, 22050); ndspChnSetFormat(ch, NDSP_FORMAT_STEREO_PCM16);
        float m[12] = {(float)volume / 100, (float)volume / 100}; ndspChnSetMix(ch, m); ndspChnSetPaused(ch, true);
        for (int i = 0; i < NW; i++) { wb[i].data_pcm16 = pcm + i * PCM * 2; wb[i].status = NDSP_WBUF_DONE; }
    }
    s32 prio = 0x30; svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    Thread th = threadCreate(reader, NULL, 8192, prio - 1, -2, false);
    tgq_tables(); LightLock_Init(&q_lk); LightSemaphore_Init(&q_sem, 0, 32000); q_first = q_count = q_stop = 0; q_size = NQ; memset(work, 0, sizeof work); memset(q, 0, sizeof q);
    for (int i = 0; i < NQ; i++) q[i].pack = chunk + i * PACK;
    u32 lim_old = 0; APT_GetAppCpuTimeLimit(&lim_old); Result lim = APT_SetAppCpuTimeLimit(80); if (R_FAILED(lim)) lim = APT_SetAppCpuTimeLimit(30);
    Thread dec[2] = {threadCreate(decoder, (void *)0, 8192, prio + 1, -2, false), R_SUCCEEDED(lim) ? threadCreate(decoder, (void *)1, 8192, prio + 1, 1, false) : NULL};
    int next = 0, heads = skipped, started = 0, end = 0, tracks = 0, shown = 0, dropped = 0, queued = 0; double t0 = 0, late = 0, late_sum = 0, off = 0; uint32_t y_us = 0, begun = now_ms();
    while (th && dec[0] && !g_quit) {
        int busy = 0;
        if (limit_s && t0 > 0 && now_s() - t0 > limit_s) break;
        if (plat_skip()) { fprintf(stderr, "[movie] skipped\n"); break; }
        // sound: unpack into whatever buffer has been played
        while (snd && cin != cout && wb[wi].status == NDSP_WBUF_DONE) {
            if (wb[wi].nsamples && queued) { played += wb[wi].nsamples; queued--; wb[wi].nsamples = 0; }
            int n = tgq_sound(comp + (cout & 255) * 1024, clen[cout & 255], wb[wi].data_pcm16, PCM); cout++;
            if (!n) continue;
            if (raw) fwrite(wb[wi].data_pcm16, 4, (size_t)n, raw);
            DSP_FlushDataCache(wb[wi].data_pcm16, (u32)n * 4); wb[wi].nsamples = (u32)n; ndspChnWaveBufAdd(ch, &wb[wi]); queued++; wi = (wi + 1) % NW;
        }
        double t = started ? now_s() - t0 : 0;
        if (started && snd && queued) {             // the clock of the CPU, pulled softly towards what is heard
            uint32_t p = 0; int run = 0; for (int i = 0; i < NW; i++) if (wb[i].nsamples && wb[i].status == NDSP_WBUF_DONE) p += wb[i].nsamples; else if (wb[i].status == NDSP_WBUF_PLAYING) run = 1;
            if (run) { double a = (played + p + ndspChnGetSamplePos(ch)) / 22050.0, d = a - t; double ad = d < 0 ? -d : d; if (ad > off && t > 1) off = ad;
                if (d > 0.5 || d < -0.5) t0 -= d; else t0 -= d / 32; t = now_s() - t0; }
        }
        // the next piece of the file
        uint32_t hd[2], chunk_head[2], have = rd.in - rd.out;
        if (!end && have >= 8) {
            take(0, hd, 8);
            if (hd[1] < 8 || hd[1] > 65536) { fprintf(stderr, "[movie] broken at %lu\n", (unsigned long)rd.out); end = 1; }
            else if (have >= hd[1]) {
                int len = (int)hd[1] - 8, go = 1;
                if (!memcmp(hd, "pIQT", 4)) {
                    int ww = 0, hh = 0; take(8, chunk_head, sizeof chunk_head);
                    if (len > PACK - 8 || !tgq_size(chunk_head, &ww, &hh)) { dropped++; next++; }
                    else if (started && next / 25.0 < t - 0.02) { dropped++; next++; }      // too late already
                    else if (ww != w || hh != h) {               // the first one, or the outro where its end is twice as wide
                        if (q_count) go = 0;
                        else { pw = w = ww; ph = h = hh; q_first = 0; q_size = w > 320 ? NQ / 2 : NQ; for (int k = 0; k < q_size; k++) q[k].yuv = yuv + k * (NQ / q_size) * PIC; continue; }
                    } else if (q_count < q_size) {
                        int k = (q_first + q_count) % q_size; take(8, q[k].pack, (uint32_t)len); memset(q[k].pack + len, 0, 8); q[k].len = len; q[k].n = next++;
                        LightLock_Lock(&q_lk); q[k].st = PACKED; q_count++; LightLock_Unlock(&q_lk); LightSemaphore_Release(&q_sem, 1);
                    } else go = 0;
                    tracks = 0;
                } else if (!memcmp(hd, "SCHl", 4)) heads++;
                else if (!memcmp(hd, "SCDl", 4)) {
                    if (tracks % (heads ? heads : 1) == (track < heads ? track : 0)) { if (cin - cout > 254 && snd) go = 0; else if (snd && len <= 1024) { take(8, comp + (cin & 255) * 1024, (uint32_t)len); clen[cin & 255] = (uint16_t)len; cin++; } }
                    if (go) tracks++;
                } else tracks = 0;
                if (go) { rd.out += hd[1]; busy = 1; }
            } else if (rd.eof) end = 1;
        } else if (rd.eof) end = 1;
        int all = q_count > 0; for (int i = 0; i < q_count; i++) if (q[(q_first + i) % q_size].st < READY) all = 0;
        if (!started && ((q_count == q_size && all) || (end && all))) { started = 1; t0 = now_s(); if (snd) ndspChnSetPaused(ch, false); t = 0; }
        // the picture whose time has come: lost and late ones go away, unless a worker is still in them
        int show = -1;
        if (started) {
            LightLock_Lock(&q_lk);
            while (q_count) {
                int k = q_first, k2 = (k + 1) % q_size, due2 = q_count > 1 && q[k2].n / 25.0 <= t && q[k2].st == READY;
                if (q[k].st == LOST || (q[k].st == READY && due2) || (q[k].st == PACKED && q[k].n / 25.0 < t - 0.04)) { q[k].st = EMPTY; q_first = k2; q_count--; dropped++; continue; }
                if (q[k].st == READY && q[k].n / 25.0 <= t + 0.004) show = k;
                break;
            }
            LightLock_Unlock(&q_lk);
        }
        if (show >= 0) {
            { double l = t - q[show].n / 25.0; late_sum += l; if (l > late) late = l; }
            uint8_t *y = q[show].yuv; uint64_t a = svcGetSystemTick();
            GSPGPU_FlushDataCache(y, (u32)(w * h * 3 / 2));
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);      // the texture is free from here on
            Y2RU_ConversionParams p = {.input_format = INPUT_YUV420_INDIV_8, .output_format = OUTPUT_RGB_16_565, .rotation = ROTATION_NONE, .block_alignment = BLOCK_8_BY_8,
                .input_line_width = (s16)w, .input_lines = (s16)h, .standard_coefficient = COEFFICIENT_ITU_R_BT_601_SCALING, .alpha = 0xFF};
            Y2RU_StopConversion(); Y2RU_SetConversionParams(&p);
            Y2RU_SetSendingY(y, (u32)(w * h), (s16)w, 0); Y2RU_SetSendingU(y + w * h, (u32)(w * h / 4), (s16)(w / 2), 0); Y2RU_SetSendingV(y + w * h * 5 / 4, (u32)(w * h / 4), (s16)(w / 2), 0);
            Y2RU_SetReceiving(tex.data, (u32)(w * h * 2), (s16)(w * 16), (s16)((tw - w) * 16));
            svcClearEvent(done); Y2RU_StartConversion(); if (svcWaitSynchronization(done, 60000000ll)) Y2RU_StopConversion();
            // the shape of the film is 1.82 or 1.33, of the screen 1.67: a bit is cut off, a bit is stretched
            float cx = h > 300 ? 7.0f * (float)w / 320 : 0, cy = h > 300 ? 0 : 12;
            Tex3DS_SubTexture st = {400, 240, cx / tw, 1 - cy / 512, ((float)w - cx) / tw, 1 - ((float)h - cy) / 512}; C2D_Image im = {&tex, &st};
            C2D_TargetClear(top, 0xff000000u); C2D_SceneBegin(top); C2D_DrawImageAt(im, 0, 0, 0, NULL, 1, 1); C3D_FrameEnd(0);
            y_us += (uint32_t)((svcGetSystemTick() - a) / 268); LightLock_Lock(&q_lk); q[show].st = EMPTY; q_first = (q_first + 1) % q_size; q_count--; LightLock_Unlock(&q_lk); shown++; busy = 1; plat_movie_shot();
        }
        if (end && !q_count && (started || !next)) {      // the sound of the intro goes on for 4 s after its last picture
            int sounding = 0; if (snd) { if (cin != cout) sounding = 1; for (int i = 0; i < NW; i++) if (wb[i].status == NDSP_WBUF_QUEUED || wb[i].status == NDSP_WBUF_PLAYING) sounding = 1; }
            if (!sounding && t > next / 25.0) { ok = 1; break; }
        }
        if (!busy) svcSleepThread(1000000);
    }
    uint32_t ms = now_ms() - begun;
    q_stop = 1; LightSemaphore_Release(&q_sem, 4); for (int i = 0; i < 2; i++) if (dec[i]) { threadJoin(dec[i], U64_MAX); threadFree(dec[i]); }
    if (R_SUCCEEDED(lim)) APT_SetAppCpuTimeLimit(lim_old);
    fprintf(stderr, "[movie] %s %dx%d: %d pictures shown, %d left out, in %lu ms; decoding %lu us (most %lu) x %lu here, %lu us (most %lu) x %lu on the second core%s, showing %lu us with the wait for the screen; linear %lu KB free\n", path, w, h, shown, dropped, (unsigned long)ms,
            (unsigned long)(work[0].n ? work[0].us / work[0].n : 0), (unsigned long)work[0].max, (unsigned long)work[0].n, (unsigned long)(work[1].n ? work[1].us / work[1].n : 0), (unsigned long)work[1].max, (unsigned long)work[1].n, dec[1] ? "" : " (refused)", (unsigned long)(shown ? y_us / (uint32_t)shown : 0), (unsigned long)linearSpaceFree() >> 10);
    fprintf(stderr, "[movie] track %d, sound %d; pictures late by %.1f ms, most %.1f; clock off the sound by at most %.1f ms\n", track, snd, shown ? late_sum * 1000 / shown : 0, late * 1000, off * 1000);
    rd.stop = 1; if (th) { threadJoin(th, U64_MAX); threadFree(th); }
    if (snd) { ndspChnWaveBufClear(ch); ndspChnReset(ch); snd_give(ch); svcSleepThread(12000000); }
gpu_out:
    if (y2) { Y2RU_StopConversion(); if (done) svcCloseHandle(done); y2rExit(); }
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW); C2D_TargetClear(top, 0xff000000u); C3D_FrameEnd(0); gspWaitForVBlank(); C3D_FrameSync();
    if (have_tex) C3D_TexDelete(&tex);
#ifdef POPTB_D3D
    { void gpu_bind_spare(void); gpu_bind_spare(); }            // before the program of citro2d is freed
#endif
    C3D_RenderTargetDelete(top); C2D_Fini();
out:
    if (c3) { C3D_Fini(); plat_movie(0); }
    if (yuv) linearFree(yuv);
    if (pcm) linearFree(pcm); free(comp); free(chunk); free(rd.mem); fclose(rd.f);
    return ok;
}

#ifdef POPTB_D3D
void gpu_film(int begin);
#define FILM(b) gpu_film(b)
#else
#define FILM(b)
#endif
void movie(CPU *R, void (*orig)(CPU *)) {
    static int old = -1; if (old < 0) old = !access("/3ds/populous/oldfmv.txt", F_OK);
    if (old) { orig(R); return; }
    char path[300]; uint32_t name = rd32(R->esp + 4), par = rd32(R->esp + 12); path_map((const char *)PTR(name), path, sizeof path);
    int track = rd32(par + 4) & 0x4000 ? (int)rd32(par + 0x7c) : 0, vol = (int)rd32(par + 0x78);
    // nobody speaks Polish in the films: the English ones (the game took a third language for it)
    { extern uint32_t g_language; char *i; if (g_language == 21) { track = 0; if ((i = strstr(path, "p3intro")) || (i = strstr(path, "P3INTRO"))) i[7] = '1'; } }
    FILE *tf = fopen("/3ds/populous/movietest.txt", "r");      // tests: lines of "file track seconds first-picture", played one after another
    if (tf) {
        char f[64]; int tr; FILM(1); gil_unlock(); raw = fopen("/3ds/populous/movie.raw", "wb");
        while (fscanf(tf, "%63s %d %f %lu", f, &tr, &limit_s, (unsigned long *)&skip_pics) == 4) { snprintf(path, sizeof path, "/3ds/populous/FMV/%s", f); play(path, tr, 100); }
        if (raw) fclose(raw); raw = NULL; limit_s = 0; skip_pics = 0; fclose(tf); gil_lock(); FILM(0); R->eax = 0; R->esp += 4; return;
    }
    FILM(1); gil_unlock(); play(path, track, vol < 0 ? 0 : vol > 100 ? 100 : vol); gil_lock(); FILM(0);
    R->eax = 0; R->esp += 4;
}
