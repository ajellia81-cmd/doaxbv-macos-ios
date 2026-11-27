/* SPDX-License-Identifier: GPL-3.0-or-later
 * First start: the game files. The app carries the game's code (compiled from
 * default.xbe on the build machine) but none of the disc's data, so the
 * player's own disc goes to Documents/DOAXBV, as an image or extracted:
 *
 *   DOAXBV/<anything>.iso|.xiso  -> extracted here into DOAXBV/disc
 *   DOAXBV/disc/default.xbe ...  -> used as it is
 *
 * default.xbe must be the USA release upstream supports (its SHA-256). The
 * status screen is a plain SDL renderer window with SDL's built-in debug font
 * (ASCII only); it is destroyed before the runner opens its own window. */
#if !defined(__APPLE__)
#define _GNU_SOURCE /* nftw on glibc, for the host-side test build */
#endif
#include "port.h"

#include <SDL3/SDL.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#if defined(__APPLE__)
#include <sys/mount.h>
#else
#include <sys/vfs.h>
#endif
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- SHA-256 (FIPS 180-4), so this file needs no platform crypto */

typedef struct { uint32_t h[8]; uint64_t bytes; uint8_t block[64]; size_t used; } Sha256;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(Sha256 *s, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        const uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(Sha256 *s)
{
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
    s->bytes = 0;
    s->used = 0;
}

static void sha_update(Sha256 *s, const uint8_t *p, size_t n)
{
    s->bytes += n;
    while (n > 0) {
        const size_t take = n < 64 - s->used ? n : 64 - s->used;
        memcpy(s->block + s->used, p, take);
        s->used += take;
        p += take;
        n -= take;
        if (s->used == 64) {
            sha_block(s, s->block);
            s->used = 0;
        }
    }
}

static void sha_hex(Sha256 *s, char out[65])
{
    const uint64_t bits = s->bytes * 8u;
    uint8_t pad = 0x80;
    sha_update(s, &pad, 1);
    pad = 0;
    while (s->used != 56) sha_update(s, &pad, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_update(s, len, 8);
    for (int i = 0; i < 8; ++i) snprintf(out + i * 8, 9, "%08x", s->h[i]);
}

bool port_sha256_file(const char *path, char hex_out[65])
{
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    Sha256 s;
    sha_init(&s);
    static uint8_t buffer[1 << 16];
    ssize_t n;
    while ((n = read(fd, buffer, sizeof buffer)) > 0) sha_update(&s, buffer, (size_t)n);
    close(fd);
    if (n < 0) return false;
    sha_hex(&s, hex_out);
    return true;
}

/* ---- files */

typedef enum { DISC_NONE, DISC_OK, DISC_WRONG, DISC_SEVERAL } DiscState;

static bool ends_with_ci(const char *s, const char *suffix)
{
    const size_t n = strlen(s), m = strlen(suffix);
    return n >= m && !strcasecmp(s + n - m, suffix);
}

static bool is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Exactly one root *.xbe, as tools/run_game.py requires. */
static DiscState check_disc(const char *disc, char *xbe, size_t size, char *hash)
{
    DIR *d = opendir(disc);
    if (!d) return DISC_NONE;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] != '.' && ends_with_ci(e->d_name, ".xbe")) {
            if (count++ == 0) snprintf(xbe, size, "%s/%s", disc, e->d_name);
        }
    }
    closedir(d);
    if (count == 0) return DISC_NONE;
    if (count > 1) return DISC_SEVERAL;
    if (!port_sha256_file(xbe, hash)) return DISC_NONE;
    return strcmp(hash, DOAXBV_XBE_SHA256) == 0 ? DISC_OK : DISC_WRONG;
}

/* Images that failed in this run; one is tried again only once it changes. */
typedef struct { char path[1024]; long long bytes; time_t mtime; } Failed;
static Failed s_failed[16];
static int s_failed_count;

static bool failed_before(const char *path, const struct stat *st)
{
    for (int i = 0; i < s_failed_count; ++i) {
        if (!strcmp(s_failed[i].path, path) && s_failed[i].bytes == (long long)st->st_size &&
            s_failed[i].mtime == st->st_mtime)
            return true;
    }
    return false;
}

static void remember_failed(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return;
    Failed *f = &s_failed[s_failed_count < 16 ? s_failed_count++ : 15];
    snprintf(f->path, sizeof f->path, "%s", path);
    f->bytes = st.st_size;
    f->mtime = st.st_mtime;
}

/* The largest disc image directly in folder that has not failed already. */
static void find_image(const char *folder, char *best, size_t size, long long *best_bytes)
{
    DIR *d = opendir(folder);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !(ends_with_ci(e->d_name, ".iso") || ends_with_ci(e->d_name, ".xiso"))) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && (long long)st.st_size > *best_bytes &&
            !failed_before(path, &st)) {
            *best_bytes = st.st_size;
            snprintf(best, size, "%s", path);
        }
    }
    closedir(d);
}

static int remove_entry(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)st; (void)ftw;
    return flag == FTW_DP ? rmdir(path) : unlink(path);
}

static void remove_tree(const char *path)
{
    if (is_dir(path)) nftw(path, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
}

static double free_gb(const char *path)
{
    struct statfs fs;
    if (statfs(path, &fs) != 0) return -1.0;
    return (double)fs.f_bavail * (double)fs.f_bsize / 1e9;
}

/* ---- the status screen */

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    bool background;
    char text[4096];
} Screen;

static void screen_open(Screen *s)
{
    if (s->window) return;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SDL_Log("[ios-port] video init failed: %s", SDL_GetError());
        return;
    }
    if (!SDL_CreateWindowAndRenderer("DOAXBV", 1280, 720, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                     &s->window, &s->renderer)) {
        SDL_Log("[ios-port] status window failed: %s", SDL_GetError());
        s->window = NULL;
        s->renderer = NULL;
    }
}

static void screen_close(Screen *s)
{
    if (s->renderer) SDL_DestroyRenderer(s->renderer);
    if (s->window) SDL_DestroyWindow(s->window);
    s->renderer = NULL;
    s->window = NULL;
}

/* Pumps events and draws s->text, word-wrapped. Returns after about wait_ms. */
static void screen_frame(Screen *s, Uint32 wait_ms)
{
    const Uint64 until = SDL_GetTicks() + wait_ms;
    do {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_TERMINATING) exit(0);
            if (e.type == SDL_EVENT_DID_ENTER_BACKGROUND) s->background = true;
            if (e.type == SDL_EVENT_WILL_ENTER_FOREGROUND) s->background = false;
        }
        if (s->renderer && !s->background) {
            int w = 0, h = 0;
            SDL_GetCurrentRenderOutputSize(s->renderer, &w, &h);
            float scale = (float)(h / 330);
            if (scale < 1.0f) scale = 1.0f;
            SDL_SetRenderScale(s->renderer, scale, scale);
            SDL_SetRenderDrawColor(s->renderer, 8, 44, 72, 255);
            SDL_RenderClear(s->renderer);
            SDL_SetRenderDrawColor(s->renderer, 235, 245, 255, 255);
            const float glyph = (float)SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
            const int columns = (int)((w / scale - 2.0f * glyph * 3.0f) / glyph);
            float y = glyph * 3.0f;
            const char *p = s->text;
            while (*p && columns > 8) {
                const char *nl = strchr(p, '\n');
                int len = nl ? (int)(nl - p) : (int)strlen(p);
                int take = len;
                if (take > columns) {
                    take = columns;
                    while (take > 0 && p[take] != ' ') --take;
                    if (take == 0) take = columns;
                }
                char line[512];
                snprintf(line, sizeof line, "%.*s", take, p);
                SDL_RenderDebugText(s->renderer, glyph * 3.0f, y, line);
                y += glyph * 1.6f;
                p += take;
                if (take == len && nl) ++p;
                else while (*p == ' ') ++p;
            }
            /* Test hook: save the screen once (tools/test_host.sh). */
            const char *dump = getenv("DOAXBV_SCREEN_DUMP");
            if (dump && *dump) {
                SDL_Surface *shot = SDL_RenderReadPixels(s->renderer, NULL);
                if (shot) {
                    SDL_SaveBMP(shot, dump);
                    SDL_DestroySurface(shot);
                }
                unsetenv("DOAXBV_SCREEN_DUMP");
            }
            SDL_RenderPresent(s->renderer);
        }
        SDL_Delay(50);
    } while (SDL_GetTicks() < until);
}

typedef struct {
    char iso[1024];
    char out[1024];
    SDL_AtomicInt done;
    int result;
} Extraction;

static int SDLCALL extraction_thread(void *data)
{
    Extraction *x = data;
    x->result = port_xiso_extract(x->iso, x->out);
    SDL_SetAtomicInt(&x->done, 1);
    return 0;
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* Extracts image into base/disc.partial and moves it to base/disc when its
   default.xbe is the supported one. Returns an error text, or NULL. */
static const char *extract_image(Screen *screen, const char *base, const char *image, long long image_bytes,
                                 const PortSettings *settings)
{
    static char error[512];
    Extraction *x = SDL_calloc(1, sizeof *x);
    if (!x) return "Out of memory.";
    snprintf(x->iso, sizeof x->iso, "%s", image);
    snprintf(x->out, sizeof x->out, "%s/disc.partial", base);
    remove_tree(x->out);
    SDL_Log("[ios-port] extracting %s (%lld bytes)", image, image_bytes);

    SDL_Thread *thread = SDL_CreateThread(extraction_thread, "xiso", x);
    if (!thread) {
        SDL_free(x);
        return "Could not start the extraction.";
    }
    const Uint64 start = SDL_GetTicks();
    while (!SDL_GetAtomicInt(&x->done)) {
        const Uint64 seconds = (SDL_GetTicks() - start) / 1000u;
        snprintf(screen->text, sizeof screen->text,
                 "DOAXBV for iOS\n\n"
                 "Extracting %s\n\n"
                 "  %lld MB, %d files   (%um %02us)\n\n"
                 "Keep the app open and the screen on. This runs once.\n",
                 base_name(image), port_xiso_bytes() / 1000000, port_xiso_files(),
                 (unsigned)(seconds / 60u), (unsigned)(seconds % 60u));
        screen_frame(screen, 250);
    }
    SDL_WaitThread(thread, NULL);
    const int result = x->result;
    SDL_Log("[ios-port] extract-xiso returned %d after %llu s: %lld bytes, %d files", result,
            (unsigned long long)((SDL_GetTicks() - start) / 1000u), port_xiso_bytes(), port_xiso_files());

    char xbe[1024], hash[65] = "";
    const DiscState state = result == 0 ? check_disc(x->out, xbe, sizeof xbe, hash) : DISC_NONE;
    if (state != DISC_OK) {
        remove_tree(x->out);
        SDL_free(x);
        if (result != 0) {
            snprintf(error, sizeof error, "%s could not be extracted (is it a complete Xbox disc image, "
                     "and is there enough free space?).", base_name(image));
        } else if (state == DISC_WRONG) {
            snprintf(error, sizeof error, "%s is not the supported disc: its default.xbe has SHA-256 %.16s..., "
                     "the USA release has %.16s...", base_name(image), hash, DOAXBV_XBE_SHA256);
        } else {
            snprintf(error, sizeof error, "%s holds no single default.xbe.", base_name(image));
        }
        return error;
    }

    char disc[1024];
    snprintf(disc, sizeof disc, "%s/disc", base);
    if (is_dir(disc)) {
        /* Never delete what the player put there; keep it aside. */
        char aside[1100];
        snprintf(aside, sizeof aside, "%s.replaced-%lld", disc, (long long)time(NULL));
        rename(disc, aside);
    }
    if (rename(x->out, disc) != 0) {
        snprintf(error, sizeof error, "Could not move the extracted files into place: %s.", strerror(errno));
        SDL_free(x);
        return error;
    }
    SDL_free(x);
    if (settings->delete_iso) {
        SDL_Log("[ios-port] extracted and verified; removing %s (delete_iso_after_extract = 1)", image);
        unlink(image);
    }
    return NULL;
}

bool port_disc_prepare(const char *base, const char *documents, const PortSettings *settings,
                       char *xbe_out, size_t xbe_size)
{
    Screen screen = {0};
    char disc[1024], xbe[1024], hash[65];
    snprintf(disc, sizeof disc, "%s/disc", base);
    char problem[600] = "";

    for (;;) {
        hash[0] = '\0';
        const DiscState state = check_disc(disc, xbe, sizeof xbe, hash);
        if (state == DISC_OK) {
            screen_close(&screen);
            snprintf(xbe_out, xbe_size, "%s", xbe);
            SDL_Log("[ios-port] disc ok: %s", xbe);
            return true;
        }

        char image[1024] = "";
        long long image_bytes = 0;
        find_image(base, image, sizeof image, &image_bytes);
        find_image(documents, image, sizeof image, &image_bytes);
        if (image[0]) {
            screen_open(&screen);
            const char *error = extract_image(&screen, base, image, image_bytes, settings);
            if (error) {
                snprintf(problem, sizeof problem, "%s", error);
                remember_failed(image);
                SDL_Log("[ios-port] %s", error);
            } else {
                problem[0] = '\0';
            }
            continue;
        }

        if (state == DISC_WRONG && !problem[0]) {
            snprintf(problem, sizeof problem, "disc/%s is not the supported USA release (SHA-256 %.16s...).",
                     base_name(xbe), hash);
        } else if (state == DISC_SEVERAL && !problem[0]) {
            snprintf(problem, sizeof problem, "disc/ holds more than one .xbe; keep only default.xbe.");
        }
        screen_open(&screen);
        snprintf(screen.text, sizeof screen.text,
                 "DOAXBV for iOS  (port %s)\n\n"
                 "Add your own Dead or Alive Xtreme Beach Volleyball (USA) disc with the Files app, "
                 "into this app's folder Documents/DOAXBV:\n\n"
                 "- one disc image (.iso or .xiso), extracted here once, or\n"
                 "- the extracted files in a folder named disc (with default.xbe in it).\n\n"
                 "%s%s"
                 "Free space: %.1f GB\n"
                 "Folder: %s\n\n"
                 "Waiting for files...",
                 DOAXBV_PORT_VERSION, problem[0] ? problem : "", problem[0] ? "\n\n" : "",
                 free_gb(base), base);
        screen_frame(&screen, 1500);
    }
}
