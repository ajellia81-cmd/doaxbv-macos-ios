/* SPDX-License-Identifier: GPL-3.0-or-later (this wrapper)
 * Links XboxDev extract-xiso (BSD-style licence, see its LICENSE.TXT; the
 * packager copies it into the app) into the port, so a disc image put in the
 * Files app can be extracted on the device, as upstream's setup does on PC.
 * tools/build_ios.sh passes -DXISO_SOURCE and -D__DARWIN__. */
#include <getopt.h>
#include <stdatomic.h>

#define main doaxbv_xiso_main
#include XISO_SOURCE
#undef main

#include "port.h"

static atomic_int s_running;

long long port_xiso_bytes(void)
{
    /* Written by the extraction thread file by file; a torn read is not
       possible for an aligned 64-bit value on arm64. */
    return (long long)s_total_bytes;
}

int port_xiso_files(void)
{
    return s_total_files;
}

int port_xiso_extract(const char *iso, const char *out_dir)
{
    if (atomic_exchange(&s_running, 1)) return -1;
    char *args[] = {"extract-xiso", "-x", "-s", "-d", (char *)out_dir, (char *)iso, NULL};
    /* getopt keeps state between calls (BSD: reset both). */
    optind = 1;
#if defined(__APPLE__) || defined(__FreeBSD__)
    optreset = 1;
#endif
    s_total_bytes = 0;
    s_total_files = 0;
    const int result = doaxbv_xiso_main(6, args);
    atomic_store(&s_running, 0);
    return result;
}
