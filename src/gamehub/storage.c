#include "storage.h"

#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>

#include "xsdk/log.h"

static const struct {
    const char *root;
    const char *label;
} k_probe_drives[GH_MAX_DRIVES] = {
    { "hdd:/",  "Internal HDD (hdd:)" },
    { "usb0:/", "USB 0 (Dedicated)"   },
    { "usb1:/", "USB 1"               },
    { "usb2:/", "USB 2"               },
    { "game:/", "Launch Drive (game:)" },
};

void gh_storage_refresh(AppState *app)
{
    app->drive_count = GH_MAX_DRIVES;
    for (uint32_t i = 0; i < GH_MAX_DRIVES; i++) {
        DriveInfo *d = &app->drives[i];
        memset(d, 0, sizeof(*d));
        snprintf(d->drive_root, sizeof(d->drive_root), "%s", k_probe_drives[i].root);
        snprintf(d->label, sizeof(d->label), "%s", k_probe_drives[i].label);

        struct statvfs st;
        memset(&st, 0, sizeof(st));
        if (statvfs(d->drive_root, &st) == 0) {
            const uint64_t unit = (st.f_frsize > 0) ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize;
            d->mounted = true;
            d->block_size = (uint32_t)unit;
            d->total_bytes = (uint64_t)st.f_blocks * unit;
            d->free_bytes = (uint64_t)st.f_bavail * unit;

            char tot_s[24];
            char free_s[24];
            gh_storage_format_size(d->total_bytes, tot_s, sizeof(tot_s));
            gh_storage_format_size(d->free_bytes, free_s, sizeof(free_s));
            xsdk_log_write("gamehub: drive %s mounted (%s free / %s total, block %u B)",
                           d->drive_root, free_s, tot_s, (unsigned)d->block_size);
        } else {
            d->mounted = false;
        }
    }
}

void gh_storage_format_size(uint64_t bytes, char *out, size_t out_size)
{
    const uint64_t mib = 1024ull * 1024ull;
    const uint64_t gib = 1024ull * mib;

    if (bytes >= gib) {
        const uint64_t whole = bytes / gib;
        const uint64_t tenths = ((bytes % gib) * 10ull) / gib;
        snprintf(out, out_size, "%llu.%llu GiB",
                 (unsigned long long)whole, (unsigned long long)tenths);
    } else if (bytes >= mib) {
        const uint64_t whole = bytes / mib;
        snprintf(out, out_size, "%llu MiB", (unsigned long long)whole);
    } else {
        const uint64_t kib = bytes / 1024ull;
        snprintf(out, out_size, "%llu KiB", (unsigned long long)kib);
    }
}
