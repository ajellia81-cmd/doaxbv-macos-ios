/* SPDX-License-Identifier: GPL-3.0-or-later
 * The iOS port library (Frameworks/libDOAXBVPort.dylib), built with the iOS SDK.
 * port/mac_entry.cpp in the converted macOS runner loads it and calls
 * doaxbv_port_main. */
#ifndef DOAXBV_IOS_PORT_H
#define DOAXBV_IOS_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_EXPORT __attribute__((visibility("default")))

/* The only supported disc: the USA release's default.xbe (upstream
   tools/build_game.py SUPPORTED_XBE_SHA256). */
#ifndef DOAXBV_XBE_SHA256
#define DOAXBV_XBE_SHA256 "053d44e885fa33c1d15d909a533f39dfbd976e97eeaf67e4fdef8438ea7e5c54"
#endif
#ifndef DOAXBV_PORT_VERSION
#define DOAXBV_PORT_VERSION "dev"
#endif

PORT_EXPORT int doaxbv_port_main(int argc, char **argv, int (*runner)(int, char **));

/* settings.c: Documents/DOAXBV/settings.ini, written with defaults when absent. */
typedef enum { PORT_TOUCH_AUTO, PORT_TOUCH_ALWAYS, PORT_TOUCH_OFF } PortTouchMode;
typedef struct {
    PortTouchMode touch;
    float touch_opacity;   /* 0.05 .. 1 */
    float touch_scale;     /* 0.5 .. 2 */
    bool delete_iso;       /* remove the image after a verified extraction */
} PortSettings;
/* Reads the file and exports the runner's RECOMP_* variables (only those not
   already set in the environment). screen_w x screen_h: the screen's pixels
   (0 x 0: unknown). */
void port_settings_load(const char *base, int screen_w, int screen_h, PortSettings *out);

/* disc_setup.c: makes sure base/disc holds the verified game files. Shows a
   status screen (its own SDL window, closed again before returning) while it
   waits for files or extracts an image. On success writes the default.xbe path. */
bool port_disc_prepare(const char *base, const char *documents, const PortSettings *settings,
                       char *xbe_out, size_t xbe_size);
/* Lower-case hex SHA-256 of a file; false when it cannot be read. */
bool port_sha256_file(const char *path, char hex_out[65]);

/* xiso_wrapper.c: XboxDev extract-xiso, linked in. Extracts iso into out_dir
   (created), skipping $SystemUpdate. Returns 0 on success. */
int port_xiso_extract(const char *iso, const char *out_dir);
/* Bytes and files extracted so far by the running port_xiso_extract. */
long long port_xiso_bytes(void);
int port_xiso_files(void);

/* touch_overlay.m */
void port_touch_install(const PortSettings *settings);
/* Holds the game (the main thread) while the app is in the background: iOS
   does not allow GPU work there. */
void port_lifecycle_install(void);

#ifdef __cplusplus
}
#endif

#endif
