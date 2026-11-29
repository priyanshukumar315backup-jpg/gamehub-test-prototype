#ifndef GAMEHUB_XEX_META_H
#define GAMEHUB_XEX_META_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool is_valid_xex2;
    bool has_execution_info;
    uint32_t media_id;
    uint32_t version;
    uint32_t base_version;
    uint32_t title_id;
    uint8_t platform;
    uint8_t executable_type;
    uint8_t disc_number;
    uint8_t disc_count;
    uint32_t savegame_id;
} XexMetadata;

// Strictly read-only XEX2 header parser.
// Validates the full 24-byte fixed XEX2 header, the entire optional header table
// against file boundaries, and the full 24-byte Execution Info (0x00040006)
// structure when present. Returns false if the file cannot be opened, is not a
// valid XEX2 container, or has a truncated/corrupt header table. If Execution Info
// is absent or has an invalid offset/bounds, has_execution_info stays false and
// title_id/version remain 0 ("Unknown").
bool gh_xex_parse_metadata_readonly(const char *path, XexMetadata *out_meta);

// Formats Xbox 360 packed 32-bit version (major[31:28].minor[27:24].build[23:8].qfe[7:0])
// or writes "Unknown" if version == 0.
void gh_xex_format_version(uint32_t version, char *out, size_t out_size);

// Formats Title ID as 8-char uppercase hex ("4D530805") or "Unknown" when title_id == 0.
void gh_format_title_id(uint32_t title_id, char *out, size_t out_size);

#endif // GAMEHUB_XEX_META_H
