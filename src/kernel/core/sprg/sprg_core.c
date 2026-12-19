#include "sprg_core.h"
#include "fs_core.h"

#define SPRG_V1_HEADER_SIZE 28u
#define SPRG_V1_PHDR_SIZE 32u
#define SPRG_V2_HEADER_SIZE 40u
#define SPRG_V2_PHDR_SIZE 48u
#define SPRG_PAGE_SIZE 4096u
#define SPRG_STREAM_CHUNK 512u

static uint32_t sprg_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t sprg_le64(const uint8_t* p) {
    return (uint64_t)sprg_le32(p) | ((uint64_t)sprg_le32(p + 4u) << 32);
}

static int sprg_has_prg_suffix(const char* path) {
    const char* end = path;

    while (*end) ++end;
    return end - path >= 4 && end[-4] == '.' &&
           end[-3] == 'p' && end[-2] == 'r' && end[-1] == 'g';
}

static int sprg_range_valid(uint64_t offset, uint64_t size, uint64_t limit) {
    return offset <= limit && size <= limit - offset;
}

/* Subtract the lower address instead of forming a possibly overflowing end. */
static int sprg_overlap(uint64_t a, uint64_t asize, uint64_t b, uint64_t bsize) {
    if (!asize || !bsize) return 0;
    return a <= b ? b - a < asize : a - b < bsize;
}

int sprg_core_read_image(uint32_t node, uint64_t offset, void* dest, uint32_t size) {
    uint8_t* buffer = dest;
    uint32_t done = 0u;

    /* The current filesystem backends represent file sizes using uint32_t. */
    if (!sprg_range_valid(offset, size, 0xffffffffu)) return SPRG_ERR_TOO_LARGE;
    if (size && !dest) return SPRG_ERR_INVALID;

    while (done < size) {
        uint32_t chunk = size - done;
        uint32_t got = 0u;
        int rc;

        if (chunk > SPRG_STREAM_CHUNK) chunk = SPRG_STREAM_CHUNK;
        rc = fs_core_read(node, (uint32_t)offset + done,
                          (char*)buffer + done, chunk, &got);
        if (rc != FS_OK || got == 0u || got > chunk) return SPRG_ERR_IO;
        done += got;
    }
    return SPRG_OK;
}

static void sprg_decode_segment(const uint8_t* record, uint32_t version, sprg_segment_t* seg) {
    seg->type = sprg_le32(record);
    if (version == SPRG_VERSION_V1) {
        seg->offset = sprg_le32(record + 4u);
        seg->vaddr = sprg_le32(record + 8u);
        seg->filesz = sprg_le32(record + 12u);
        seg->memsz = sprg_le32(record + 16u);
        seg->flags = sprg_le32(record + 20u);
        seg->align = sprg_le32(record + 24u);
        seg->reserved = sprg_le32(record + 28u);
    } else {
        seg->flags = sprg_le32(record + 4u);
        seg->offset = sprg_le64(record + 8u);
        seg->vaddr = sprg_le64(record + 16u);
        seg->filesz = sprg_le64(record + 24u);
        seg->memsz = sprg_le64(record + 32u);
        seg->align = sprg_le64(record + 40u);
        seg->reserved = 0u;
    }
}

static int sprg_validate_segment(const sprg_image_t* image, const sprg_segment_t* seg,
                                 uint64_t first_data) {
    if (seg->type != SPRG_PHDR_LOAD) return SPRG_ERR_UNSUPPORTED;
    if (seg->filesz > seg->memsz || seg->reserved ||
        !sprg_range_valid(seg->offset, seg->filesz, image->file_size) ||
        !sprg_range_valid(seg->vaddr, seg->memsz, image->version == SPRG_VERSION_V1
                                               ? 0xffffffffu : ~(uint64_t)0) ||
        (seg->flags & ~(SPRG_FLAG_R | SPRG_FLAG_W | SPRG_FLAG_X))) {
        return SPRG_ERR_BAD_HEADER;
    }

    if (image->version == SPRG_VERSION_V2 &&
        (!seg->memsz || seg->align < SPRG_PAGE_SIZE ||
         (seg->align & (seg->align - 1u)) || (seg->vaddr & (seg->align - 1u)) ||
         (seg->filesz && seg->offset < first_data) ||
         !(seg->flags & SPRG_FLAG_R) ||
         ((seg->flags & SPRG_FLAG_W) && (seg->flags & SPRG_FLAG_X)))) {
        return SPRG_ERR_BAD_HEADER;
    }
    return SPRG_OK;
}

static int sprg_parse(uint32_t node, uint32_t expected_arch, sprg_image_t* image) {
    uint8_t header[SPRG_V2_HEADER_SIZE];
    uint8_t record[SPRG_V2_PHDR_SIZE];
    uint32_t header_size;
    uint32_t record_size;
    uint32_t flags;
    uint32_t i;
    uint64_t phoff;
    uint64_t first_data;
    int valid_entry = 0;
    int rc;

    rc = sprg_core_read_image(node, 0u, header, 8u);
    if (rc != SPRG_OK) return rc;
    if (header[0] != SPRG_MAGIC0 || header[1] != SPRG_MAGIC1 ||
        header[2] != SPRG_MAGIC2 || header[3] != SPRG_MAGIC3) return SPRG_ERR_BAD_MAGIC;

    image->version = sprg_le32(header + 4u);
    if (image->version == SPRG_VERSION_V1) {
        header_size = SPRG_V1_HEADER_SIZE;
        record_size = SPRG_V1_PHDR_SIZE;
    } else if (image->version == SPRG_VERSION_V2) {
        header_size = SPRG_V2_HEADER_SIZE;
        record_size = SPRG_V2_PHDR_SIZE;
    } else {
        return SPRG_ERR_BAD_VERSION;
    }

    rc = sprg_core_read_image(node, 8u, header + 8u, header_size - 8u);
    if (rc != SPRG_OK) return rc;
    image->arch = sprg_le32(header + 8u);
    if (image->arch != expected_arch) return SPRG_ERR_BAD_ARCH;

    if (image->version == SPRG_VERSION_V1) {
        image->entry = sprg_le32(header + 12u);
        phoff = sprg_le32(header + 16u);
        image->segment_count = sprg_le32(header + 20u);
        flags = sprg_le32(header + 24u);
    } else {
        flags = sprg_le32(header + 12u) | sprg_le32(header + 36u);
        image->entry = sprg_le64(header + 16u);
        phoff = sprg_le64(header + 24u);
        image->segment_count = sprg_le32(header + 32u);
    }

    if (flags || !image->segment_count || image->segment_count > SPRG_MAX_PHDRS ||
        phoff < header_size ||
        !sprg_range_valid(phoff, image->segment_count * record_size, image->file_size)) {
        return SPRG_ERR_BAD_HEADER;
    }
    first_data = phoff + image->segment_count * record_size;

    for (i = 0u; i < image->segment_count; ++i) {
        sprg_segment_t* seg = &image->segments[i];
        uint32_t j;

        rc = sprg_core_read_image(node, phoff + i * record_size, record, record_size);
        if (rc != SPRG_OK) return rc;
        sprg_decode_segment(record, image->version, seg);
        rc = sprg_validate_segment(image, seg, first_data);
        if (rc != SPRG_OK) return rc;

        for (j = 0u; j < i; ++j) {
            const sprg_segment_t* other = &image->segments[j];
            if (sprg_overlap(seg->vaddr, seg->memsz, other->vaddr, other->memsz) ||
                (image->version == SPRG_VERSION_V2 &&
                 sprg_overlap(seg->offset, seg->filesz, other->offset, other->filesz))) {
                return SPRG_ERR_BAD_HEADER;
            }
        }

        if ((seg->flags & SPRG_FLAG_X) && image->entry >= seg->vaddr &&
            image->entry - seg->vaddr < (image->version == SPRG_VERSION_V1
                                        ? seg->memsz : seg->filesz)) valid_entry = 1;
    }

    return valid_entry ? SPRG_OK : SPRG_ERR_BAD_HEADER;
}

int sprg_core_open_image(const char* path, uint32_t expected_arch,
                         sprg_image_t* out_image, uint32_t* out_node) {
    fs_stat_t st;
    uint32_t node;
    int rc;

    if (!path || !out_image || !out_node || !sprg_has_prg_suffix(path)) return SPRG_ERR_INVALID;
    rc = fs_core_access(path, 1u);
    if (rc != FS_OK) return rc == FS_ERR_NOT_FOUND ? SPRG_ERR_NOT_FOUND : SPRG_ERR_ACCESS;
    rc = fs_core_open(path, FS_O_RDONLY, &node);
    if (rc != FS_OK) return rc == FS_ERR_NOT_FOUND ? SPRG_ERR_NOT_FOUND : SPRG_ERR_OPEN;

    if (fs_core_fstat(node, &st) != FS_OK || (st.mode & 0170000u) != FS_MODE_FILE) {
        (void)fs_core_close(node);
        return SPRG_ERR_STAT;
    }
    if (fs_core_pin_exec(node) != FS_OK) {
        (void)fs_core_close(node);
        return SPRG_ERR_PIN;
    }

    out_image->file_size = st.size;
    rc = sprg_parse(node, expected_arch, out_image);
    if (rc != SPRG_OK) {
        sprg_core_close_image(node);
        return rc;
    }
    *out_node = node;
    return SPRG_OK;
}

void sprg_core_close_image(uint32_t node) {
    fs_core_unpin_exec(node);
    (void)fs_core_close(node);
}

int sprg_core_validate_file(const char* path, uint32_t expected_arch,
                            sprg_image_t* out_image) {
    uint32_t node;
    int rc = sprg_core_open_image(path, expected_arch, out_image, &node);

    if (rc == SPRG_OK) sprg_core_close_image(node);
    return rc;
}

int sprg_core_load_file(const char* path, uint32_t expected_arch,
                        uintptr_t user_min, uintptr_t user_max,
                        sprg_image_t* out_image) {
    uint32_t node;
    uint32_t i;
    int rc;

    if (user_min >= user_max) return SPRG_ERR_INVALID;
    rc = sprg_core_open_image(path, expected_arch, out_image, &node);
    if (rc != SPRG_OK) return rc;

    for (i = 0u; i < out_image->segment_count; ++i) {
        const sprg_segment_t* seg = &out_image->segments[i];
        uint8_t* start;
        uintptr_t j;

        if (seg->vaddr < user_min || !sprg_range_valid(seg->vaddr, seg->memsz, user_max)) {
            rc = SPRG_ERR_BAD_HEADER;
            break;
        }

        start = (uint8_t*)(uintptr_t)seg->vaddr;
        rc = sprg_core_read_image(node, seg->offset, start, (uint32_t)seg->filesz);
        if (rc != SPRG_OK) break;
        for (j = (uintptr_t)seg->filesz; j < (uintptr_t)seg->memsz; ++j) start[j] = 0u;
    }

    sprg_core_close_image(node);
    return rc;
}

const char* sprg_core_error_string(int rc) {
    switch (rc) {
    case SPRG_ERR_INVALID: return "Invalid SPRG argument/path";
    case SPRG_ERR_NOT_FOUND: return "SPRG file not found";
    case SPRG_ERR_TOO_LARGE: return "SPRG size exceeds supported range";
    case SPRG_ERR_BAD_MAGIC: return "Invalid SPRG signature";
    case SPRG_ERR_BAD_VERSION: return "Unsupported SPRG version";
    case SPRG_ERR_BAD_ARCH: return "Wrong SPRG architecture";
    case SPRG_ERR_BAD_HEADER: return "Invalid SPRG header, segments or entry";
    case SPRG_ERR_UNSUPPORTED: return "Unsupported SPRG segment type";
    case SPRG_ERR_IO: return "SPRG file read failed or returned short data";
    case SPRG_ERR_ACCESS: return "SPRG execute access check failed";
    case SPRG_ERR_OPEN: return "SPRG file open failed";
    case SPRG_ERR_STAT: return "SPRG file metadata/type check failed";
    case SPRG_ERR_PIN: return "SPRG executable pin failed";
    default: return "Unknown SPRG error";
    }
}
