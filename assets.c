#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fontconfig/fontconfig.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// Clang omits assembler-only .incbin inputs from its dependency file.
// Check each path so Blood rebuilds this object when an asset changes.
#if !__has_include("assets/fonts/anton.ttf") || \
    !__has_include("assets/fonts/openmono-brand-700.ttf") || \
    !__has_include("assets/fonts/openmono-kinky-400.ttf") || \
    !__has_include("assets/fonts/anton-OFL.txt") || \
    !__has_include("assets/fonts/OpenMono-OFL.txt") || \
    !__has_include("helpers/control.py") || \
    !__has_include("helpers/devices.py") || \
    !__has_include("helpers/network.py") || \
    !__has_include("helpers/usage.py")
#error "Missing Vein font, license or desktop helper"
#endif

// Keep a single read-only copy of each file in the executable. Text needs
// a trailing NUL for Blood's CStr. The TTF byte count excludes that byte.
#define FILE_BYTES(path) ".incbin \"" path "\"\n"
#define ASSET(key, contents)                                      \
    __asm__(".pushsection .rodata\n" #key ":\n" contents          \
            ".byte 0\n" #key "_end:\n.popsection\n");             \
    extern const char key[], key##_end[]

ASSET(anton, FILE_BYTES("assets/fonts/anton.ttf"));
ASSET(brand, FILE_BYTES("assets/fonts/openmono-brand-700.ttf"));
ASSET(kinky, FILE_BYTES("assets/fonts/openmono-kinky-400.ttf"));
ASSET(licenses, FILE_BYTES("assets/fonts/anton-OFL.txt") ".byte 10\n"
                FILE_BYTES("assets/fonts/OpenMono-OFL.txt"));
ASSET(control_py, FILE_BYTES("helpers/control.py"));
ASSET(devices_py, FILE_BYTES("helpers/devices.py"));
ASSET(network_py, FILE_BYTES("helpers/network.py"));
ASSET(usage_py, FILE_BYTES("helpers/usage.py"));

const char *vein_assets_licenses(void) {
    return licenses;
}

const char *vein_assets_helper(const char *name) {
    if (!strcmp(name, "control")) return control_py;
    if (!strcmp(name, "devices")) return devices_py;
    if (!strcmp(name, "network")) return network_py;
    if (!strcmp(name, "usage")) return usage_py;
    return "raise SystemExit(2)";
}

static void add_font(const char *name, const char *bytes, const char *end) {
    int fd = memfd_create(name, MFD_CLOEXEC);
    if (fd < 0) return;
    size_t remaining = (uintptr_t)end - (uintptr_t)bytes - 1;
    while (remaining) {
        ssize_t n = write(fd, bytes, remaining);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            close(fd);
            return;
        }
        bytes += n;
        remaining -= (size_t)n;
    }

    // Pango reopens the path on demand. Retain registered descriptors for
    // this process only. A failed registration falls back to system fonts.
    char path[48];
    snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
    if (!FcConfigAppFontAddFile(FcConfigGetCurrent(), (const FcChar8 *)path)) close(fd);
}

// Called once on the UI thread, before GTK or Pango initialization.
void vein_assets_fonts(void) {
    static int registered;
    if (registered) return;
    registered = 1;
    add_font("anton.ttf", anton, anton_end);
    add_font("openmono-brand-700.ttf", brand, brand_end);
    add_font("openmono-kinky-400.ttf", kinky, kinky_end);
}
