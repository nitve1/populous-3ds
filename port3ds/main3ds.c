// 3DS entry point: loads the player's popTB.exe from the SD card and runs the recompiled code.
#include "../runtime/handles.h"
#include "../runtime/table.h"
#include <ctype.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/stat.h>
#include "plat3ds.h"

#define GAME_DIR "/3ds/populous"
char g_cmdline[512] = "popTB.exe";
const char *g_exe_name = "popTB.exe";
uint32_t g_hwnd, g_wndproc;
const FnEntry *fn_table; int fn_table_len;
const ImportEntry *import_table; int import_table_len;
void mem_init_image(uint32_t size);
void hook_enter(CPU *R, uint32_t f) { (void)R; (void)f; }
void hook_leave(CPU *R, uint32_t f) { (void)R; (void)f; }
int trace_on;
void trace_rec(CPU *R, uint32_t a) { (void)R; (void)a; }

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static uint32_t load_exe(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) rt_fatal("cannot open sdmc:%s\nCopy your game folder there.", path);
    static uint8_t hd[0x1000];
    fread(hd, 1, sizeof hd, f);
    uint32_t pe = le32(hd + 0x3c);
    if (pe > 0xc00 || le32(hd + pe) != 0x4550) rt_fatal("%s is not a PE file", path);
    int nsec = le16(hd + pe + 6), optsz = le16(hd + pe + 20);
    const uint8_t *opt = hd + pe + 24, *sec = opt + optsz;
    if (le32(opt + 28) != 0x400000 || !le32(opt + 136)) rt_fatal("unexpected image base");
    uint32_t rel = le32(opt + 136), relend = rel + le32(opt + 140);
    mem_init_image(le32(opt + 56)); { int lean_reserve(void); lean_reserve(); }
    memcpy(PTR(GUEST_IMAGE_BASE), hd, le32(opt + 60) < sizeof hd ? le32(opt + 60) : sizeof hd);
    for (int i = 0; i < nsec; i++, sec += 40) {
        uint32_t vsz = le32(sec + 8), va = le32(sec + 12), raw = le32(sec + 16), off = le32(sec + 20);
        uint32_t k = raw < vsz || !vsz ? raw : vsz;
        fseek(f, (long)off, SEEK_SET);
        if (fread(PTR(GUEST_IMAGE_BASE + va), 1, k, f) != k) WARN("short section %d", i);
    }
    fclose(f);
    // base relocations, exactly what recomp/rebase.py did for the generated code
    while (rel < relend) {
        uint32_t page = rd32(GUEST_IMAGE_BASE + rel), n = rd32(GUEST_IMAGE_BASE + rel + 4);
        if (n < 8) break;
        for (uint32_t k = 8; k < n; k += 2) {
            uint32_t e = rd16(GUEST_IMAGE_BASE + rel + k), a = GUEST_IMAGE_BASE + page + (e & 0xfff);
            if (e >> 12 == 3) wr32(a, rd32(a) - 0x400000 + GUEST_IMAGE_BASE);
        }
        rel += n;
    }
    extern bool g_image_ready; g_image_ready = true;
    return GUEST_IMAGE_BASE + le32(opt + 16);
}
uint32_t module_handle(const char *name) { return name ? 0 : GUEST_IMAGE_BASE; }
uint32_t module_export(uint32_t base, const char *name) { (void)base; (void)name; return 0; }

static void bind_imports(void) {
    int missing = 0;
    for (int i = 0; i < import_table_len; i++) {
        const ImportEntry *e = &import_table[i];
        uint32_t a = shim_addr(e->name);
        if (!a) {
            if (strstr(e->name, "@@3")) a = gmalloc(256);
            else { a = thunk_new(NULL, e->name); missing++; fprintf(stderr, "import without shim: %s!%s\n", e->dll, e->name); }
        }
        wr32(e->iat, a);
    }
    fprintf(stderr, "imports: %d, unimplemented: %d\n", import_table_len, missing);
}

unsigned long __stacksize__ = 512 * 1024;
#ifdef POPTB_D3D
unsigned long __ctru_linear_heap_size = 14 * 1024 * 1024;   // and the textures
#else
unsigned long __ctru_linear_heap_size = 4608 * 1024;   // framebuffers, sound and the pictures of movies; everything else goes to the C heap
#endif
#ifdef POPTB_D3D
#define EXE "D3DPopTB.exe"
#else
#define EXE "popTB.exe"
#endif

int g_argc; char **g_argv;
int main(int argc, char **argv) {
    g_argc = argc; g_argv = argv;
    plat_init();
    struct stat st;
    if (stat(GAME_DIR "/verbose.txt", &st) == 0) rt_verbose = 1;
    snprintf(g_root, sizeof g_root, "%s", GAME_DIR);
    fn_table = gen_fn_table; fn_table_len = gen_fn_table_len;
    import_table = gen_import_table; import_table_len = gen_import_table_len;
    uint32_t entry = load_exe(GAME_DIR "/" EXE);
    bind_imports();
    void gil_mine(void); gil_mine(); gil_lock();
    CPU *R = cpu_new_thread();
    fprintf(stderr, "entry 0x%x\n", (unsigned)entry);
    guest_call(R, entry, 0);
    fprintf(stderr, "entry returned\n");
    plat_quit(0);
}
