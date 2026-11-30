/* SPDX-License-Identifier: GPL-3.0-or-later
 * doaxbv_port_main: called by port/mac_entry.cpp in the converted runner, on
 * the main thread, once SDL's UIApplicationMain has finished launching.
 *
 * Documents/DOAXBV (the app's Documents folder; inside LiveContainer the data
 * folder LiveContainer gives the app):
 *   disc/          the extracted disc (and the game's saves, as upstream keeps
 *                  them beside default.xbe)
 *   settings.ini   options (written with defaults on the first start)
 *   UserMusic/     custom soundtracks (upstream docs/custom-soundtracks.md)
 *   Screenshots/
 *   logs/          the last runs' output, for bug reports
 */
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#include <SDL3/SDL.h>

#include <dirent.h>
#include <dlfcn.h>
#include <CommonCrypto/CommonHMAC.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#include "port.h"

static const int kLogsKept = 5;

static SDL_LogOutputFunction s_default_log;
static void *s_default_log_data;

/* SDL_Log on Apple goes to the unified log only; also write it to the run log. */
static void SDLCALL log_output(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    (void)userdata;
    fprintf(stderr, "%s\n", message);
    if (s_default_log) s_default_log(s_default_log_data, category, priority, message);
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* stdout and stderr (the runner's own output) go to logs/run-<time>.log. */
static void open_run_log(const char *base)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/logs", base);
    mkdir(dir, 0755);

    /* Keep the newest kLogsKept - 1 earlier runs. */
    DIR *d = opendir(dir);
    char *names[256];
    int count = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) && count < 256) {
        if (!strncmp(e->d_name, "run-", 4) && strstr(e->d_name, ".log")) names[count++] = strdup(e->d_name);
    }
    if (d) closedir(d);
    qsort(names, (size_t)count, sizeof names[0], compare_names);
    for (int i = 0; i < count; ++i) {
        if (i < count - (kLogsKept - 1)) {
            char old[PATH_MAX];
            snprintf(old, sizeof old, "%s/%s", dir, names[i]);
            unlink(old);
        }
        free(names[i]);
    }

    char stamp[32], path[PATH_MAX];
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    snprintf(path, sizeof path, "%s/run-%s.log", dir, stamp);
    if (freopen(path, "a", stderr)) {
        setvbuf(stderr, NULL, _IONBF, 0);
        dup2(fileno(stderr), fileno(stdout));
        setvbuf(stdout, NULL, _IOLBF, 0);
    }
    SDL_GetLogOutputFunction(&s_default_log, &s_default_log_data);
    SDL_SetLogOutputFunction(log_output, NULL);
}

/* The check build's stub runner (port/check/stub_runner.cpp) exports
   doaxbv_check_build; it needs no disc. */
static bool is_check_build(int (*runner)(int, char **))
{
    Dl_info info;
    void *image = NULL;
    if (dladdr((const void *)runner, &info) && info.dli_fname) image = dlopen(info.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
    if (!image) image = dlopen(NULL, RTLD_LAZY);
    return image && dlsym(image, "doaxbv_check_build") != NULL;
}

static void make_dir(NSString *path)
{
    [NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil];
}

/* A doaxuser.dat holds two records, each [8-byte XOR checksum][20-byte
   signature][0x44 bytes][data]: 0x2178 bytes of data at 0, 0x970 at 0x21d8.
   The game checks each signature as a non-roamable save:
       HMAC-SHA1(hard disk key, HMAC-SHA1(title signature key, data))
   with the keys of the console that wrote it. Under the runtime the title
   signature key is 16 zero bytes and the hard disk key comes from its EEPROM
   stand-in, 0x11..0x20, so a save from a real Xbox reads as damaged.
   Re-signing it with those keys makes it the runtime's own. A record whose
   checksum does not match its data is left alone. */
static int port_resign_doax_save(NSString *path, bool write)
{
    NSMutableData *file = [NSMutableData dataWithContentsOfFile:path];
    if (file.length != 0x2ba8u) return -1;
    uint8_t *bytes = file.mutableBytes;
    static const struct { size_t at, size; } records[] = {{0x0000u, 0x2178u}, {0x21d8u, 0x970u}};
    uint8_t title_key[16] = {0}, hd_key[16];
    for (int i = 0; i < 16; ++i) hd_key[i] = (uint8_t)(0x11 + i);
    int signed_records = 0;
    for (size_t r = 0; r < 2; ++r) {
        uint8_t *record = bytes + records[r].at;
        const uint8_t *data = record + 0x60u;
        const size_t size = records[r].size;
        uint64_t sum = 0;
        for (size_t i = 0; i + 8u <= size; i += 8u) {
            uint64_t word;
            memcpy(&word, data + i, 8u);
            sum ^= word;
        }
        for (size_t i = size & ~(size_t)7u; i < size; ++i) sum ^= (uint64_t)data[i] << (8u * (i & 7u));
        uint64_t stored;
        memcpy(&stored, record, 8u);
        if (stored != sum) {
            if (write) SDL_Log("[ios-port] %s record %zu: checksum does not match its data",
                               path.lastPathComponent.UTF8String, r);
            return -2; /* not a DOAX save as known: leave it */
        }
        uint8_t inner[CC_SHA1_DIGEST_LENGTH], outer[CC_SHA1_DIGEST_LENGTH];
        CCHmac(kCCHmacAlgSHA1, title_key, sizeof title_key, data, size, inner);
        CCHmac(kCCHmacAlgSHA1, hd_key, sizeof hd_key, inner, sizeof inner, outer);
        if (memcmp(record + 8u, outer, sizeof outer) == 0) continue;
        memcpy(record + 8u, outer, sizeof outer);
        ++signed_records;
    }
    if (write && signed_records > 0) [file writeToFile:path atomically:YES];
    return signed_records;
}

/* Saves. The game keeps them in <disc>/.recomp-storage/partition1/UDATA/
   54430007/<save>/ (doaxuser.dat, SaveMeta.xbx), which the Files app does
   not show (a folder starting with a dot). So:
   - every start copies UDATA to Documents/DOAXBV/Saves (a backup to look at);
   - saves put in Documents/DOAXBV/SaveImport (any layout: each folder that
     holds a doaxuser.dat is one save, a TitleMeta.xbx beside them goes too)
     are copied in, after a dated backup of what was there, and the folder is
     renamed SaveImport.imported-<date>. */
static void port_saves(NSString *root, NSString *disc)
{
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *title = [disc stringByAppendingPathComponent:@".recomp-storage/partition1/UDATA/54430007"];
    NSString *udata = title.stringByDeletingLastPathComponent;
    NSDateFormatter *format = [NSDateFormatter new];
    format.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *stamp = [format stringFromDate:NSDate.date];

    NSString *import = [root stringByAppendingPathComponent:@"SaveImport"];
    NSMutableArray<NSString *> *saves = [NSMutableArray array];
    NSMutableArray<NSString *> *title_files = [NSMutableArray array];
    NSDirectoryEnumerator *walk = [fm enumeratorAtPath:import];
    for (NSString *relative in walk) {
        NSString *name = relative.lastPathComponent;
        NSString *full = [import stringByAppendingPathComponent:relative];
        if ([name caseInsensitiveCompare:@"doaxuser.dat"] == NSOrderedSame) {
            [saves addObject:full.stringByDeletingLastPathComponent];
        } else if ([name caseInsensitiveCompare:@"TitleMeta.xbx"] == NSOrderedSame ||
                   [name caseInsensitiveCompare:@"TitleImage.xbx"] == NSOrderedSame) {
            [title_files addObject:full];
        }
    }
    if (saves.count > 0) {
        if ([fm fileExistsAtPath:udata]) {
            NSString *backup = [root stringByAppendingPathComponent:
                [NSString stringWithFormat:@"Saves-before-import-%@", stamp]];
            [fm copyItemAtPath:udata toPath:backup error:nil];
            SDL_Log("[ios-port] saves before the import kept in %s", backup.lastPathComponent.UTF8String);
        }
        make_dir(title);
        for (NSString *save in saves) {
            NSString *to = [title stringByAppendingPathComponent:save.lastPathComponent];
            [fm removeItemAtPath:to error:nil];
            NSError *error = nil;
            if ([fm copyItemAtPath:save toPath:to error:&error]) {
                SDL_Log("[ios-port] imported save %s", save.lastPathComponent.UTF8String);
            } else {
                SDL_Log("[ios-port] could not import save %s: %s", save.lastPathComponent.UTF8String,
                        error.localizedDescription.UTF8String);
            }
        }
        for (NSString *file in title_files) {
            NSString *to = [title stringByAppendingPathComponent:file.lastPathComponent];
            if (![fm fileExistsAtPath:to]) [fm copyItemAtPath:file toPath:to error:nil];
        }
        [fm moveItemAtPath:import
                    toPath:[root stringByAppendingPathComponent:[NSString stringWithFormat:@"SaveImport.imported-%@", stamp]]
                     error:nil];
    }
    make_dir(import);

    /* Every save, imported now or before, that another console signed gets
       this runtime's signatures, once a save the runtime wrote itself shows
       that they are worked out right (it needs no change): a wrong guess
       would otherwise spoil good saves. */
    NSMutableArray<NSString *> *files = [NSMutableArray array];
    for (NSString *slot in [fm contentsOfDirectoryAtPath:title error:nil]) {
        NSString *folder = [title stringByAppendingPathComponent:slot];
        for (NSString *name in [fm contentsOfDirectoryAtPath:folder error:nil]) {
            if ([name caseInsensitiveCompare:@"doaxuser.dat"] == NSOrderedSame)
                [files addObject:[folder stringByAppendingPathComponent:name]];
        }
    }
    bool confirmed = false;
    for (NSString *file in files) confirmed |= port_resign_doax_save(file, false) == 0;
    for (NSString *file in files) {
        NSString *slot = file.stringByDeletingLastPathComponent.lastPathComponent;
        const int differ = port_resign_doax_save(file, false);
        if (differ <= 0) continue;
        if (!confirmed) {
            SDL_Log("[ios-port] save %s is signed by another console; no save of this runtime to check the "
                    "keys against yet, so it is left as it is (save once in the game, then start again)", slot.UTF8String);
            continue;
        }
        port_resign_doax_save(file, true);
        SDL_Log("[ios-port] save %s: %d record(s) signed for this runtime", slot.UTF8String, differ);
    }

    NSString *visible = [root stringByAppendingPathComponent:@"Saves"];
    if ([fm fileExistsAtPath:udata]) {
        [fm removeItemAtPath:visible error:nil];
        [fm copyItemAtPath:udata toPath:visible error:nil];
    }
}

PORT_EXPORT int doaxbv_port_main(int argc, char **argv, int (*runner)(int, char **))
{
    char base[PATH_MAX], documents[PATH_MAX];
    @autoreleasepool {
        NSString *docs = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents"];
        NSString *root = [docs stringByAppendingPathComponent:@"DOAXBV"];
        for (NSString *sub in @[@"", @"UserMusic", @"Screenshots", @"logs"]) {
            make_dir(sub.length ? [root stringByAppendingPathComponent:sub] : root);
        }
        snprintf(base, sizeof base, "%s", root.fileSystemRepresentation);
        snprintf(documents, sizeof documents, "%s", docs.fileSystemRepresentation);
    }
    open_run_log(base);

    char machine[64] = "?";
    size_t machine_size = sizeof machine;
    sysctlbyname("hw.machine", machine, &machine_size, NULL, 0);
    SDL_Log("[ios-port] DOAXBV iOS port %s on %s, iOS %s, SDL %d.%d.%d", DOAXBV_PORT_VERSION, machine,
            UIDevice.currentDevice.systemVersion.UTF8String,
            SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
            SDL_VERSIONNUM_MICRO(SDL_GetVersion()));
    SDL_Log("[ios-port] folder %s", base);

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    /* Edge swipes need a second swipe, so the touch controls near the edges work. */
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");

    /* The screen's pixels (an iPhone 18 Pro Max: 1320 x 2868, portrait). */
    const CGSize pixels = UIScreen.mainScreen.nativeBounds.size;
    SDL_Log("[ios-port] screen %.0f x %.0f pixels, %ld Hz, thermal state %ld", pixels.width, pixels.height,
            (long)UIScreen.mainScreen.maximumFramesPerSecond, (long)NSProcessInfo.processInfo.thermalState);
    PortSettings settings;
    port_settings_load(base, (int)pixels.width, (int)pixels.height, &settings);

    char xbe[PATH_MAX];
    if (is_check_build(runner)) {
        SDL_Log("[ios-port] check build: no disc needed");
        snprintf(xbe, sizeof xbe, "%s/disc/default.xbe", base);
    } else if (!port_disc_prepare(base, documents, &settings, xbe, sizeof xbe)) {
        return 1;
    }

    port_lifecycle_install();
    port_touch_install(&settings);

    /* As tools/run_game.py: the disc folder is the working directory. */
    char disc[PATH_MAX];
    snprintf(disc, sizeof disc, "%s", xbe);
    char *slash = strrchr(disc, '/');
    if (slash) *slash = '\0';
    if (chdir(disc) != 0 && chdir(base) != 0) SDL_Log("[ios-port] chdir %s failed", disc);
    @autoreleasepool {
        port_saves(@(base), @(disc));
    }

    char *args[] = {argc > 0 && argv && argv[0] ? argv[0] : "DOAXBV", "--xbe", xbe, "--vsync", NULL};
    SDL_Log("[ios-port] starting the runner: --xbe %s --vsync", xbe);
    const int result = runner(4, args);
    SDL_Log("[ios-port] the runner returned %d", result);
    return result;
}
