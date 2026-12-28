// Sound on the 3DS audio DSP. The game's mixer library (QMixer.dll) is replaced here call by call: every game
// channel gets its own DSP channel, which does resampling, volume and mixing without using the CPU.
// The last DSP channel plays the output of runtime/dsound.c (movies).
#include <3ds.h>
#include "../runtime/rt.h"
#include <SDL3/SDL.h>
#include <unistd.h>

#define NCH 64
#define NWAVE 128
#define VOICES 23          // 24 DSP channels, the last one is for DirectSound
#define NBUF 4
#define BUFSZ 8192

typedef struct { int used, stream, rate, chans, bits, align; uint32_t data, len, cb, user, block; } Wave;
typedef struct {
    int playing, paused, voice, eof;      // voice -1: none
    uint32_t gen;                         // changes on every start and stop; stale notifications are dropped
    Wave w; uint32_t hwave;
    uint32_t endcb, enduser; int loops;
    uint32_t seg[2], segcap, seglen[2], segpos; int cur, last;   // stream: two blocks in guest memory
    uint32_t pos;                         // memory wave: bytes consumed
    int vol; uint32_t freq;
    int placed; float p[3];               // 0 none, 1 cartesian, 2 polar (azimuth, + is right; range, 32767 = maxd; elevation)
    float mind, maxd, scale;
    volatile int dirty; int fed, held, put_off;                        // stream: got its first block; ticks of waiting for the card
} Chan;

static Wave waves[NWAVE];
static Chan ch[NCH];
static int nch, ready = -1, voice_used[VOICES];
static ndspWaveBuf wb[VOICES][NBUF];
static LightLock lk;
static float l_pos[3], l_front[3] = {0, 0, 1}, l_top[3] = {0, 1, 0};
static float d_min = 1, d_max = 200, d_scale = 1;
static uint32_t st_never, st_long; static uint32_t t_play[NCH];      // stopped before their first block; ms of the longest wait for one
static uint32_t st_play, st_novoice, st_cb, st_under;

// with sounddump.txt on the card: every block given to the DSP goes to sound.raw as {ms, channel, rate, format,
// bytes, left and right gain in 1/1000}, samples
static FILE *dump;
static uint64_t st_time;          // spent in the game's decoders (with waiting)
extern uint32_t mus_packed; extern unsigned long long mp2_time;   // of that in runtime/mp2.c

static float F(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static void rdv(uint32_t p, float *v) { for (int i = 0; i < 3; i++) v[i] = F(rd32(p + 4u * (uint32_t)i)); }

static int dsp_start(void) {
    if (ready >= 0) return ready;
    LightLock_Init(&lk);
    Result r = ndspInit();
    ready = R_SUCCEEDED(r);
    if (access("/3ds/populous/sounddump.txt", F_OK) == 0) dump = fopen("/3ds/populous/sound.raw", "wb");
    if (!ready) { fprintf(stderr, "no sound: ndspInit %08lx (is sdmc:/3ds/dspfirm.cdc there?)\n", (unsigned long)r); return 0; }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetClippingMode(NDSP_CLIP_SOFT);
    if (access("/3ds/populous/mute.txt", F_OK) == 0) ndspSetMasterVol(0);   // for tests with sounddump.txt
    u8 *m = linearAlloc(VOICES * NBUF * BUFSZ);
    if (!m) { fprintf(stderr, "no sound: linear memory\n"); ndspExit(); return ready = 0; }
    for (int v = 0; v < VOICES; v++) for (int i = 0; i < NBUF; i++) { wb[v][i].data_vaddr = m; wb[v][i].status = NDSP_WBUF_DONE; m += BUFSZ; }
    return 1;
}

int snd_take(void) {           // a channel of the DSP for the sound of a movie, -1: none
    if (!dsp_start()) return -1;
    LightLock_Lock(&lk); int v = VOICES - 1; while (v >= 0 && voice_used[v]) v--; if (v >= 0) voice_used[v] = 1; LightLock_Unlock(&lk); return v;
}
void snd_give(int v) { LightLock_Lock(&lk); voice_used[v] = 0; LightLock_Unlock(&lk); }

static void mix(Chan *c) {
    if (c->voice < 0) return;
    float v = c->vol / 32767.0f, l = 1, r = 1;
    if (c->placed) {
        float d, side;
        if (c->placed == 2) { d = c->p[1] / 32767 * c->maxd; side = sinf(c->p[0] * (float)M_PI / 180) * cosf(c->p[2] * (float)M_PI / 180); }
        else {
            float q[3], *f = l_front, *t = l_top;
            for (int i = 0; i < 3; i++) q[i] = c->p[i] - l_pos[i];
            float x = t[1] * f[2] - t[2] * f[1], y = t[2] * f[0] - t[0] * f[2], z = t[0] * f[1] - t[1] * f[0];
            float n = sqrtf(x * x + y * y + z * z);
            d = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            side = d > 1e-4f && n > 1e-6f ? (q[0] * x + q[1] * y + q[2] * z) / (n * d) : 0;
        }
        if (d > c->maxd) d = c->maxd;
        if (d > c->mind) v *= c->mind / (c->mind + c->scale * (d - c->mind));
        float a = (side + 1) * (float)M_PI / 4;   // constant power
        l = cosf(a) * (float)M_SQRT2; r = sinf(a) * (float)M_SQRT2;
    }
    float m[12] = {v * l, v * r};
    ndspChnSetMix(c->voice, m);
}

static void stop(Chan *c) {   // lk held
    if (c->playing && c->w.stream && !c->fed) st_never++;
    c->gen++; c->fed = c->held = c->put_off = 0;
    c->playing = 0;
    if (c->voice >= 0) { ndspChnWaveBufClear(c->voice); voice_used[c->voice] = 0; c->voice = -1; }
}

static void record(Chan *c, const void *p, uint32_t n) {
    float m[12]; ndspChnGetMix(c->voice, m);
    int32_t h[7] = {(int32_t)now_ms(), (int32_t)(c - ch), (int32_t)ndspChnGetRate(c->voice), c->w.chans * 100 + c->w.bits, (int32_t)n, (int32_t)(m[0] * 1000), (int32_t)(m[1] * 1000)};
    fwrite(h, 4, 7, dump); fwrite(p, 1, n, dump);
}

// next bytes of the channel's wave into dst; 0 when nothing is there (yet)
static uint32_t pull(Chan *c, u8 *dst, uint32_t want) {
    uint32_t got = 0;
    while (got < want && !c->eof) {
        uint32_t src, n;
        if (c->w.stream) {
            if (!c->seglen[c->cur]) { if (c->last) c->eof = 1; break; }
            src = c->seg[c->cur] + c->segpos; n = c->seglen[c->cur] - c->segpos;
        } else { src = c->w.data + c->pos; n = c->w.len - c->pos; }
        if (n > want - got) n = want - got;
        memcpy(dst + got, PTR(src), n);
        got += n;
        if (c->w.stream) { c->segpos += n; if (c->segpos >= c->seglen[c->cur]) { c->seglen[c->cur] = 0; c->segpos = 0; c->cur ^= 1; } }
        else { c->pos += n; if (c->pos >= c->w.len) { if (c->loops) { if (c->loops > 0) c->loops--; c->pos = 0; } else c->eof = 1; } }
    }
    if (c->w.bits == 8) for (uint32_t i = 0; i < got; i++) dst[i] ^= 0x80;   // the DSP takes signed samples
    return got;
}

// Feeds the DSP. Guest code (stream blocks, end notifications) is only called with the GIL and without lk.
extern volatile int g_quit;
void sf_close(void); int sound_waits(int ch, int fresh); extern int snd_chan; extern uint32_t g_sf[5];
void snd_quit(void) { sf_close(); if (ready == 1) ndspExit(); }
extern volatile int g_idle; volatile uint32_t snd_busy; LightEvent snd_go; int snd_goes;      // the game goes to sleep now
#ifdef BENCH
// The user heard all sound go away once, while everything was fed as it should be. So the DSP's own mix is listened to: how long it was silent
// (libctru's ndspSetCapture does nothing at all.) Number 6 of the DSP's shared areas is the finished mix: 160 pairs, in two banks
extern void *ndspVars[16][2]; static uint32_t ear_got, ear_most, ear_peak, ear_drop, ear_t, ear_said;
static void ear_listen(uint32_t now, int playing) {
    uint32_t top = 0; for (int b = 0; b < 2; b++) { const volatile s16 *s = ndspVars[6][b]; if (!s) return; for (int i = 0; i < 320; i += 7) { int v = s[i]; if (v < 0) v = -v; if ((uint32_t)v > top) top = (uint32_t)v; } }
    ear_got++; if (top > ear_peak) ear_peak = top; if (!ear_t) ear_t = now;
    if (top < 24 && playing) { uint32_t q = now - ear_t; if (q > ear_most) ear_most = q; if (q > 300 && !ear_said) { ear_said = 1; fprintf(stderr, "[ear] silent since %lu ms, %d channels play, dropped %lu\n", (unsigned long)ear_t, playing, (unsigned long)ndspGetDroppedFrames()); } }
    else { if (ear_said) fprintf(stderr, "[ear] sound again at %lu ms, after %lu\n", (unsigned long)now, (unsigned long)(now - ear_t)); ear_said = 0; ear_t = now; }
}
static void ear_say(void) { uint32_t d = ndspGetDroppedFrames(); fprintf(stderr, "[ear] listened %lu times, loudest %lu, longest silence %lu ms; the DSP's frames dropped %lu of %lu\n", (unsigned long)ear_got, (unsigned long)ear_peak, (unsigned long)ear_most, (unsigned long)(d - ear_drop), (unsigned long)ndspGetFrameCount()); ear_drop = d; ear_got = ear_peak = ear_most = 0; }
#endif
static void feeder(void *arg) {
    (void)arg;
    CPU *R = NULL;
    for (;;) {
        if (!snd_goes) { LightEvent_Init(&snd_go, RESET_ONESHOT); __sync_synchronize(); snd_goes = 1; }
        LightEvent_WaitTimeout(&snd_go, 10000000);
        if (g_quit) threadExit(0);
        uint32_t need[NCH], fin[NCH]; int nneed = 0, nfin = 0; uint8_t needi[NCH], fini[NCH];
        static struct { ndspWaveBuf *w; uint32_t gen, n; uint8_t ch; } full[VOICES * NBUF]; int nfull = 0;
        LightLock_Lock(&lk);
        for (int i = 0; i < nch; i++) {
            Chan *c = &ch[i];
            if (c->dirty) { c->dirty = 0; __sync_synchronize(); mix(c); }      // the game sets volume and place in every frame; the sums are done here
            if (!c->playing || c->paused) continue;
            int busy = 0;
            if (c->voice >= 0) for (int b = 0; b < NBUF; b++) {
                ndspWaveBuf *w = &wb[c->voice][b];
                if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) { busy++; continue; }
                uint32_t n = pull(c, (u8 *)w->data_vaddr, BUFSZ / (uint32_t)c->w.align * (uint32_t)c->w.align);
                if (n < (uint32_t)c->w.align) continue;
                if (dump) record(c, w->data_vaddr, n);
                full[nfull].w = w; full[nfull].gen = c->gen; full[nfull].n = n; full[nfull++].ch = (uint8_t)i; busy++;
            }
            if (c->w.stream && !c->last && (!c->seglen[0] || !c->seglen[1])) { needi[nneed] = (uint8_t)i; need[nneed++] = c->gen; }
            if (!busy && !c->eof) st_under++;
            if (c->eof && !busy) { fini[nfin] = (uint8_t)i; fin[nfin++] = c->gen; }
        }
        LightLock_Unlock(&lk);
        // The flush is a request to a system process on the second core, behind our own worker there. It was made with the lock held, and the
        // game stood still at every start and stop of a sound: 3 to 4 ms a picture in a battle on the ordinary 3DS (profile of 2026-12-28).
        // Only this thread writes the buffers, so what was stopped meanwhile is simply not given to the DSP.
        if (nfull) {
            for (int k = 0; k < nfull; k++) DSP_FlushDataCache(full[k].w->data_vaddr, full[k].n);
            LightLock_Lock(&lk);
            for (int k = 0; k < nfull; k++) {
                Chan *c = &ch[full[k].ch]; ndspWaveBuf *w = full[k].w; if (c->gen != full[k].gen || c->voice < 0) continue;
                void *data = (void *)w->data_vaddr;
                memset(w, 0, sizeof *w); w->data_vaddr = data; w->nsamples = full[k].n / (uint32_t)c->w.align;
                ndspChnWaveBufAdd(c->voice, w);
            }
            LightLock_Unlock(&lk);
        }
        for (int k = 0; k < nneed; k++) {
            Chan *c = &ch[needi[k]];
            // not from the card while the game waits for this thread: data on its way gets time, as long as the DSP has something to play
            int busy = 0; if (c->voice >= 0) for (int b = 0; b < NBUF; b++) busy += wb[c->voice][b].status == NDSP_WBUF_QUEUED || wb[c->voice][b].status == NDSP_WBUF_PLAYING;
            // (nothing to play is better than the whole game standing still: it stops only this sound, for as long as the card needs)
#ifdef SLOWTEST
            extern int slow_old; if (slow_old) { if (sound_waits(needi[k], !c->fed) && (busy > 1 || (!c->fed && c->held < 30))) { c->held++; continue; } } else
#endif
            if (sound_waits(needi[k], !c->fed) && c->held < 300) { c->held++; continue; }
            // A block takes 3 ms on an ordinary 3DS, before the game's turn, and several often came together: pictures were late for it. It waits for the
            // game to sleep until its next picture: as long as the DSP has three of its four buffers (0.18 s each) to play, with two of them 0.1 s more
            if (c->fed && !g_idle && (busy > 2 || (busy == 2 && c->put_off < 10) || (c->seglen[0] + c->seglen[1] && c->put_off < 15))) { c->put_off += busy < 3; continue; }
            c->put_off = 0; gil_lock();
            if (!R) R = cpu_new_thread();
            if (c->gen == need[k]) {
                int s = c->seglen[c->cur] ? c->cur ^ 1 : c->cur;
                extern uint64_t g_aside_t; uint64_t t0 = svcGetSystemTick() - g_aside_t;       // the time on this core
                snd_chan = needi[k]; uint32_t more = guest_call(R, c->w.cb, 3, c->seg[s], c->w.block, c->w.user); snd_chan = -1; if (!c->fed) { uint32_t d = now_ms() - t_play[c - ch]; if (d > st_long) st_long = d; } c->fed = 1; c->held = 0;
                st_cb++; { uint64_t d = svcGetSystemTick() - g_aside_t - t0; st_time += d; snd_busy += (uint32_t)(d / 268); }
                LightLock_Lock(&lk);   // the call may have slept and let the game stop the channel
                if (c->gen == need[k]) { if (more) c->seglen[s] = c->w.block; else c->last = 1; }
                LightLock_Unlock(&lk);
            }
            gil_unlock();
        }
        for (int k = 0; k < nfin; k++) {
            Chan *c = &ch[fini[k]];
            gil_lock();
            if (!R) R = cpu_new_thread();
            if (c->gen == fin[k]) {
                uint32_t cb = c->endcb, user = c->enduser, h = c->hwave;
                LightLock_Lock(&lk); stop(c); LightLock_Unlock(&lk);
                if (cb) guest_call(R, cb, 3, (uint32_t)fini[k], h, user);
            }
            gil_unlock();
        }
        static uint32_t t; uint32_t now = now_ms();
#ifdef BENCH
        { int on = 0; for (int i = 0; i < nch; i++) on += ch[i].playing && !ch[i].paused; ear_listen(now, on); if (now - t >= 5000) ear_say(); }
#endif
        if (now - t >= 5000) {
            t = now;
            if (dump) fflush(dump);
            int on = 0; for (int i = 0; i < nch; i++) on += ch[i].playing;
            fprintf(stderr, "[snd] on %d, started %lu, no voice %lu, blocks %lu, empty %lu, decoding %lu ms, music %lu, %lu packed\n", on, (unsigned long)st_play,
                    (unsigned long)st_novoice, (unsigned long)st_cb, (unsigned long)st_under, (unsigned long)(st_time / 268111), (unsigned long)(mp2_time / 268111), (unsigned long)mus_packed); mus_packed = 0; st_time = mp2_time = 0;
            fprintf(stderr, "[snd] never heard %lu, longest wait for the first block %lu ms\n", (unsigned long)st_never, (unsigned long)st_long); st_long = 0; extern uint32_t g_unpacked, g_unpack_s; extern uint64_t g_unpack_t; extern uint32_t g_unpack_here, g_late; fprintf(stderr, "[snd] effects unpacked: %lu blocks, %lu samples, %lu ms; on the main core %lu; late %lu\n", (unsigned long)g_unpacked, (unsigned long)g_unpack_s, (unsigned long)(g_unpack_t / 268111), (unsigned long)g_unpack_here, (unsigned long)g_late); g_unpacked = g_unpack_s = g_unpack_here = g_late = 0; g_unpack_t = 0;
            fprintf(stderr, "[snd] pages read ahead %lu, %lu ms; missed %lu, %lu ms; pages in them %lu\n", (unsigned long)g_sf[0], (unsigned long)g_sf[2] / 1000, (unsigned long)g_sf[1], (unsigned long)g_sf[3] / 1000, (unsigned long)g_sf[4]); memset(g_sf, 0, sizeof g_sf);
        }
    }
}

// ---------------- QMixer ----------------
#define CH(i) Chan *c = (i) < (uint32_t)nch ? &ch[i] : NULL; if (!c) return 0xb
#define ONE(n, max) do { static int k_; if (k_++ < (max)) fprintf(stderr, "[snd] " n); } while (0)

SHIM(QSWaveMixInitEx, 1) { fprintf(stderr, "[snd] init, flags %lx\n", (unsigned long)rd32(ARG(0) + 4)); return (uint32_t)dsp_start(); }
SHIM(QSWaveMixActivate, 2) { return 0; }
SHIM(QSWaveMixOpenChannel, 3) {
    nch = (int)ARG(1) < NCH ? (int)ARG(1) : NCH;
    for (int i = 0; i < nch; i++) { Chan *c = &ch[i]; memset(c, 0, sizeof *c); c->voice = -1; c->vol = 32767; c->mind = d_min; c->maxd = d_max; c->scale = d_scale; }
    fprintf(stderr, "[snd] %lu channels\n", (unsigned long)ARG(1));
    static int started;
    if (!started) { started = 1; if (!threadCreate(feeder, NULL, 32 * 1024, 0x20, -2, true)) fprintf(stderr, "[snd] no thread\n"); }
    return 0;
}
SHIM(QSWaveMixCloseSession, 1) {
    LightLock_Lock(&lk); for (int i = 0; i < nch; i++) stop(&ch[i]); LightLock_Unlock(&lk);
    return 0;
}
SHIM(QSWaveMixGetDirectSound, 2) { return 0; }
SHIM(QSWaveMixPump, 0) { return 0; }
SHIM(QSWaveMixSetOptions, 3) { return 0; }
SHIM(QSWaveMixSetSpeakerPlacement, 2) { return 0; }
SHIM(QSWaveMixSetSpeedOfSound, 3) { return 0; }
SHIM(QSWaveMixSetPanRate, 4) { return 0; }
SHIM(QSWaveMixSetSourceCone, 6) { return 0; }
SHIM(QSWaveMixSetListenerVelocity, 3) { return 0; }
SHIM(QSWaveMixSetSourceVelocity, 4) { return 0; }
SHIM(QSWaveMixConfigureChannel, 5) { return 0; }
SHIM(QSWaveMixEnableChannel, 4) {
    static int k; if (k++ < 12) fprintf(stderr, "[snd] enable ch %lu flags %lx %lx\n", (unsigned long)ARG(1), (unsigned long)ARG(2), (unsigned long)ARG(3));
    return 0;
}

// {format, data, bytes, ...} with flag 8, {format, block bytes, callback, user} with flags 0x11
SHIM(QSWaveMixOpenWaveEx, 3) {
    uint32_t p = ARG(1), fl = ARG(2), f = rd32(p);
    int i = 0; while (i < NWAVE && waves[i].used) i++;
    if (i == NWAVE) { ONE("out of waves\n", 5); return 0; }
    Wave *w = &waves[i]; memset(w, 0, sizeof *w);
    w->chans = (int)rd16(f + 2); w->rate = (int)rd32(f + 4); w->bits = (int)rd16(f + 14); w->align = w->chans * w->bits / 8;
    if ((w->bits != 8 && w->bits != 16) || w->chans < 1 || w->chans > 2) { fprintf(stderr, "[snd] format %d ch %d bit\n", w->chans, w->bits); return 0; }
    if (fl & 1) { w->stream = 1; w->block = rd32(p + 4); w->cb = rd32(p + 8); w->user = rd32(p + 12); }
    else { w->data = rd32(p + 4); w->len = rd32(p + 8) / (uint32_t)w->align * (uint32_t)w->align; }
    w->used = 1;
    static int k; if (k++ < 40) fprintf(stderr, "[snd] wave %d: %d Hz %d ch %d bit, %s %lu\n", i, w->rate, w->chans, w->bits, w->stream ? "block" : "bytes", (unsigned long)(w->stream ? w->block : w->len));
    return 0x5000u + (uint32_t)i;
}
SHIM(QSWaveMixFreeWave, 2) {
    uint32_t h = ARG(1); if (h - 0x5000u >= NWAVE) return 0xb;
    LightLock_Lock(&lk);
    for (int i = 0; i < nch; i++) if (ch[i].playing && ch[i].hwave == h) stop(&ch[i]);
    waves[h - 0x5000u].used = 0;
    LightLock_Unlock(&lk);
    return 0;
}
SHIM(QSWaveMixPlayEx, 6) {
    CH(ARG(1));
    uint32_t h = ARG(3), pp = ARG(5);
    if (h - 0x5000u >= NWAVE || !waves[h - 0x5000u].used) return 0xb;
    Wave *w = &waves[h - 0x5000u];
    if (w->stream && c->segcap < w->block) {
        for (int i = 0; i < 2; i++) { if (c->seg[i]) gfree(c->seg[i]); c->seg[i] = gmalloc(w->block); }
        c->segcap = w->block;
    }
    LightLock_Lock(&lk);
    stop(c);
    c->w = *w; c->hwave = h; c->loops = (int)ARG(4);
    c->endcb = pp ? rd32(pp + 12) : 0; c->enduser = pp ? rd32(pp + 16) : 0;
    c->seglen[0] = c->seglen[1] = c->segpos = c->pos = 0; c->cur = c->last = c->eof = c->paused = 0;
    c->freq = 0;
    int v = 0; while (v < VOICES && voice_used[v]) v++;
    if (v < VOICES) {
        voice_used[v] = 1; c->voice = v;
        ndspChnReset(v);
        ndspChnSetInterp(v, NDSP_INTERP_LINEAR);
        ndspChnSetRate(v, (float)w->rate);
        ndspChnSetFormat(v, NDSP_CHANNELS(w->chans) | NDSP_ENCODING(w->bits == 16 ? NDSP_ENCODING_PCM16 : NDSP_ENCODING_PCM8));
        for (int b = 0; b < NBUF; b++) wb[v][b].status = NDSP_WBUF_DONE;
        mix(c);
    } else { st_novoice++; if (!w->stream) c->eof = 1; }   // a sample ends at once, a stream waits silently
    c->playing = 1; st_play++; t_play[c - ch] = now_ms();
    LightLock_Unlock(&lk);
    return 0;
}
static uint32_t each(uint32_t i, uint32_t fl, int op) {
    LightLock_Lock(&lk);
    for (int k = 0; k < nch; k++) if ((fl & 1) || (uint32_t)k == i) {
        Chan *c = &ch[k];
        if (op == 0) stop(c);
        else { c->paused = op == 1; if (c->voice >= 0) ndspChnSetPaused(c->voice, op == 1); }
    }
    LightLock_Unlock(&lk);
    return 0;
}
SHIM(QSWaveMixStopChannel, 3) { return each(ARG(1), ARG(2), 0); }
SHIM(QSWaveMixPauseChannel, 3) { return each(ARG(1), ARG(2), 1); }
SHIM(QSWaveMixRestartChannel, 3) { return each(ARG(1), ARG(2), 2); }

SHIM(QSWaveMixSetVolume, 4) {
    CH(ARG(1)); int v = (int)ARG(3); if (c->vol != v) { c->vol = v; c->dirty = 1; }
    return 0;
}
SHIM(QSWaveMixSetFrequency, 4) {
    CH(ARG(1)); LightLock_Lock(&lk); c->freq = ARG(3);
    if (c->voice >= 0 && c->freq) ndspChnSetRate(c->voice, (float)c->freq);
    LightLock_Unlock(&lk);
    return 0;
}
static void trace3(const char *n, uint32_t i, const float *v) {
    static int k; if (k++ < 60) fprintf(stderr, "[snd] %s %lu: %.2f %.2f %.2f\n", n, (unsigned long)i, v[0], v[1], v[2]);
}
SHIM(QSWaveMixSetSourcePosition, 4) {
    CH(ARG(1)); float v[3]; rdv(ARG(3), v); if (c->placed == 1 && !memcmp(v, c->p, sizeof v)) return 0; memcpy(c->p, v, sizeof v); c->placed = 1; c->dirty = 1;
    trace3("source", ARG(1), c->p);
    return 0;
}
SHIM(QSWaveMixSetPosition, 4) {
    CH(ARG(1)); float v[3]; for (uint32_t i = 0; i < 3; i++) v[i] = (float)(int32_t)rd32(ARG(3) + 4 * i); if (c->placed == 2 && !memcmp(v, c->p, sizeof v)) return 0; memcpy(c->p, v, sizeof v); c->placed = 2; c->dirty = 1;
    trace3("polar", ARG(1), c->p);
    return 0;
}
SHIM(QSWaveMixSetDistanceMapping, 4) {
    uint32_t p = ARG(3); float a = F(rd32(p + 4)), b = F(rd32(p + 8)), s = F(rd32(p + 12));
    LightLock_Lock(&lk);
    for (int k = 0; k < nch; k++) if ((ARG(2) & 1) || (uint32_t)k == ARG(1)) { ch[k].mind = a; ch[k].maxd = b; ch[k].scale = s; mix(&ch[k]); }
    LightLock_Unlock(&lk);
    float v[3] = {a, b, s}; trace3("distance", ARG(1), v);
    return 0;
}
static void remix(void) { for (int k = 0; k < nch; k++) if (ch[k].playing && ch[k].placed == 1) mix(&ch[k]); }
SHIM(QSWaveMixSetListenerPosition, 3) {
    LightLock_Lock(&lk); rdv(ARG(1), l_pos); remix(); LightLock_Unlock(&lk);
    trace3("listener", 0, l_pos);
    return 0;
}
SHIM(QSWaveMixSetListenerOrientation, 4) {
    LightLock_Lock(&lk); rdv(ARG(1), l_front); rdv(ARG(2), l_top); remix(); LightLock_Unlock(&lk);
    trace3("front", 0, l_front); trace3("top", 0, l_top);
    return 0;
}

// ---------------- the SDL audio stream of runtime/dsound.c ----------------
#define SFR 512
struct SDL_AudioStream { SDL_AudioStreamCallback cb; void *ud; ndspWaveBuf w[NBUF]; int cur; };
static void sdl_thread(void *arg) {
    SDL_AudioStream *s = arg;
    for (;;) {
        while (g_quit) svcSleepThread(1000000000);
        for (int i = 0; i < NBUF; i++) {
            ndspWaveBuf *w = &s->w[i];
            if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) continue;
            s->cur = i;
            s->cb(s->ud, s, SFR * 8, SFR * 8);
            DSP_FlushDataCache(w->data_vaddr, SFR * 4);
            ndspChnWaveBufAdd(VOICES, w);
        }
        svcSleepThread(8000000);
    }
}
SDL_AudioStream *SDL_OpenAudioDeviceStream(int dev, const SDL_AudioSpec *spec, SDL_AudioStreamCallback cb, void *ud) {
    static SDL_AudioStream s;
    if (!dsp_start()) return NULL;
    s16 *m = linearAlloc(NBUF * SFR * 4);
    if (!m) return NULL;
    memset(m, 0, NBUF * SFR * 4);
    s.cb = cb; s.ud = ud;
    for (int i = 0; i < NBUF; i++) { s.w[i].data_vaddr = m + i * SFR * 2; s.w[i].nsamples = SFR; s.w[i].status = NDSP_WBUF_DONE; }
    ndspChnReset(VOICES);
    ndspChnSetInterp(VOICES, NDSP_INTERP_LINEAR);
    ndspChnSetRate(VOICES, (float)spec->freq);
    ndspChnSetFormat(VOICES, NDSP_FORMAT_STEREO_PCM16);
    return threadCreate(sdl_thread, &s, 16 * 1024, 0x20, -2, true) ? &s : NULL;
}
int SDL_PutAudioStreamData(SDL_AudioStream *s, const void *buf, int len) {
    const float *f = buf; s16 *d = (s16 *)s->w[s->cur].data_vaddr;
    int n = len / 4; if (n > SFR * 2) n = SFR * 2;
    for (int i = 0; i < n; i++) d[i] = (s16)(f[i] * 32767.0f);
    if (dump) { int32_t h[7] = {(int32_t)now_ms(), 99, 22050, 216, n * 2, 1000, 1000}; fwrite(h, 4, 7, dump); fwrite(d, 2, (size_t)n, dump); }
    return 1;
}
int SDL_ResumeAudioStreamDevice(SDL_AudioStream *s) { (void)s; return 1; }
const char *SDL_GetError(void) { return "DSP not available"; }
