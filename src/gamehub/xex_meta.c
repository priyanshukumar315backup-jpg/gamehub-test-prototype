#include "xex_meta.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

enum {
    XEX2_BASE_HEADER_BYTES = 24,
    XEX2_OPT_ENTRY_BYTES = 8,
    XEX2_MAX_OPT_HEADERS = 256,
    XEX2_OPT_EXECUTION_INFO = 0x00040006,
    XEX2_EXEC_INFO_BYTES = 24,
};

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           ((uint32_t)p[3]);
}

bool gh_xex_parse_metadata_readonly(const char *path, XexMetadata *out_meta)
{
    if (path == NULL || out_meta == NULL) {
        return false;
    }
    memset(out_meta, 0, sizeof(*out_meta));

    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }

    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    const long raw_file_size = ftell(fp);
    if (raw_file_size < (long)XEX2_BASE_HEADER_BYTES) {
        fclose(fp);
        return false;
    }
    const uint64_t file_size = (uint64_t)raw_file_size;
    if (fseek(fp, 0L, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }

    // 1. Validate full 24-byte fixed XEX2 header:
    //    +0x00 magic ("XEX2")
    //    +0x04 module_flags
    //    +0x08 pe_data_offset
    //    +0x0C reserved (0)
    //    +0x10 security_info_offset
    //    +0x14 optional_header_count
    uint8_t base[XEX2_BASE_HEADER_BYTES];
    if (fread(base, 1, sizeof(base), fp) != sizeof(base)) {
        fclose(fp);
        return false;
    }
    if (base[0] != 'X' || base[1] != 'E' || base[2] != 'X' || base[3] != '2') {
        fclose(fp);
        return false;
    }

    const uint32_t pe_data_offset = read_be32(&base[8]);
    // base[12..15] is reserved in XEX2; do not reject valid XEX2 containers on an assumed value.
    const uint32_t security_info_offset = read_be32(&base[16]);
    const uint32_t opt_count = read_be32(&base[20]);

    if (opt_count > (uint32_t)XEX2_MAX_OPT_HEADERS) {
        fclose(fp);
        return false;
    }

    const uint64_t opt_table_bytes = (uint64_t)opt_count * (uint64_t)XEX2_OPT_ENTRY_BYTES;
    const uint64_t opt_table_end = (uint64_t)XEX2_BASE_HEADER_BYTES + opt_table_bytes;
    if (opt_table_end > file_size) {
        fclose(fp);
        return false;
    }

    if ((uint64_t)pe_data_offset < opt_table_end || (uint64_t)pe_data_offset > file_size) {
        fclose(fp);
        return false;
    }
    if ((uint64_t)security_info_offset < opt_table_end ||
        security_info_offset >= pe_data_offset ||
        (uint64_t)security_info_offset >= file_size) {
        fclose(fp);
        return false;
    }

    // 2. Read and validate the ENTIRE optional header table against file boundaries
    bool found_exec_info = false;
    uint32_t exec_offset = 0u;
    for (uint32_t i = 0; i < opt_count; i++) {
        uint8_t entry[XEX2_OPT_ENTRY_BYTES];
        if (fread(entry, 1, sizeof(entry), fp) != sizeof(entry)) {
            fclose(fp);
            return false; // Truncated optional header table: fail closed
        }
        const uint32_t key = read_be32(&entry[0]);
        const uint32_t val = read_be32(&entry[4]);
        if (key == (uint32_t)XEX2_OPT_EXECUTION_INFO && !found_exec_info) {
            found_exec_info = true;
            exec_offset = val;
        }
    }

    out_meta->is_valid_xex2 = true;

    // 3. Validate and read the full 24-byte Execution Info (0x00040006) structure.
    //    If absent or if its offset/size falls outside [opt_table_end, pe_data_offset]
    //    or file_size, leave has_execution_info = false and title_id/version = 0 ("Unknown").
    if (found_exec_info) {
        const uint64_t exec_off64 = (uint64_t)exec_offset;
        const bool within_header =
            (exec_off64 >= opt_table_end) &&
            (exec_off64 <= (uint64_t)pe_data_offset) &&
            ((uint64_t)pe_data_offset - exec_off64 >= (uint64_t)XEX2_EXEC_INFO_BYTES);
        const bool within_file =
            (exec_off64 <= file_size) &&
            (file_size - exec_off64 >= (uint64_t)XEX2_EXEC_INFO_BYTES);

        if (within_header && within_file && fseek(fp, (long)exec_off64, SEEK_SET) == 0) {
            uint8_t exec_buf[XEX2_EXEC_INFO_BYTES];
            if (fread(exec_buf, 1, sizeof(exec_buf), fp) == sizeof(exec_buf)) {
                out_meta->has_execution_info = true;
                out_meta->media_id = read_be32(&exec_buf[0]);
                out_meta->version = read_be32(&exec_buf[4]);
                out_meta->base_version = read_be32(&exec_buf[8]);
                out_meta->title_id = read_be32(&exec_buf[12]);
                out_meta->platform = exec_buf[16];
                out_meta->executable_type = exec_buf[17];
                out_meta->disc_number = exec_buf[18];
                out_meta->disc_count = exec_buf[19];
                out_meta->savegame_id = read_be32(&exec_buf[20]);
            }
        }
    }

    fclose(fp);
    return true;
}

void gh_xex_format_version(uint32_t version, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (version == 0u) {
        snprintf(out, out_size, "Unknown");
        return;
    }
    const unsigned major = (unsigned)((version >> 28) & 0xFu);
    const unsigned minor = (unsigned)((version >> 24) & 0xFu);
    const unsigned build = (unsigned)((version >> 8) & 0xFFFFu);
    const unsigned qfe   = (unsigned)(version & 0xFFu);
    snprintf(out, out_size, "%u.%u.%u.%u", major, minor, build, qfe);
}

void gh_format_title_id(uint32_t title_id, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (title_id == 0u) {
        snprintf(out, out_size, "Unknown");
        return;
    }
    snprintf(out, out_size, "%08X", (unsigned)title_id);
}
