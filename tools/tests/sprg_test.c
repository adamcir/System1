#include <assert.h>
#include <string.h>

#include "fs_core.h"
#include "sprg_core.h"

#define LARGE_SIZE (128u * 1024u)
#define V2_HEADER_SIZE 40u
#define V2_PHDR_SIZE 48u

static uint8_t bytes[LARGE_SIZE];
static uint32_t file_size;
static uint32_t open_count;
static uint32_t pin_count;

int fs_core_open(const char* path, uint32_t flags, uint32_t* node) {
    assert(strcmp(path, "/bin/test.prg") == 0 && flags == FS_O_RDONLY);
    ++open_count;
    *node = 1u;
    return FS_OK;
}

int fs_core_read(uint32_t node, uint32_t offset, char* buf, uint32_t cap,
                 uint32_t* got) {
    assert(node == 1u && open_count == 1u);
    if (offset >= file_size) {
        *got = 0u;
        return FS_OK;
    }
    *got = file_size - offset;
    if (*got > cap) *got = cap;
    memcpy(buf, bytes + offset, *got);
    return FS_OK;
}

int fs_core_close(uint32_t node) {
    assert(node == 1u && open_count == 1u && pin_count == 0u);
    --open_count;
    return FS_OK;
}

int fs_core_pin_exec(uint32_t node) {
    assert(node == 1u && open_count == 1u && pin_count == 0u);
    ++pin_count;
    return FS_OK;
}

void fs_core_unpin_exec(uint32_t node) {
    assert(node == 1u && open_count == 1u && pin_count == 1u);
    --pin_count;
}

int fs_core_access(const char* path, uint32_t mode) {
    assert(strcmp(path, "/bin/test.prg") == 0 && mode == 1u);
    return FS_OK;
}

int fs_stat(const char* path, fs_stat_t* stat) {
    assert(strcmp(path, "/bin/test.prg") == 0);
    stat->mode = FS_MODE_FILE;
    stat->size = file_size;
    return FS_OK;
}

int fs_core_fstat(uint32_t node, fs_stat_t* stat) {
    assert(node == 1u && open_count == 1u);
    return fs_stat("/bin/test.prg", stat);
}

static void put32(uint32_t off, uint32_t value) {
    for (uint32_t i = 0u; i < 4u; ++i) bytes[off + i] = (uint8_t)(value >> (i * 8u));
}

static void put64(uint32_t off, uint64_t value) {
    put32(off, (uint32_t)value);
    put32(off + 4u, (uint32_t)(value >> 32u));
}

static void v2_image(void) {
    memset(bytes, 0, sizeof(bytes));
    memcpy(bytes, "SPRG", 4u);
    file_size = sizeof(bytes);
    put32(4u, 2u);
    put32(8u, SPRG_ARCH_I386);
    put64(16u, 0x40000000u);
    put64(24u, V2_HEADER_SIZE);
    put32(32u, 1u);
    const uint32_t phdr = V2_HEADER_SIZE;
    const uint32_t data = phdr + V2_PHDR_SIZE;
    put32(phdr, SPRG_PHDR_LOAD);
    put32(phdr + 4u, SPRG_FLAG_R | SPRG_FLAG_X);
    put64(phdr + 8u, data);
    put64(phdr + 16u, 0x40000000u);
    put64(phdr + 24u, file_size - data);
    put64(phdr + 32u, file_size);
    put64(phdr + 40u, 4096u);
    bytes[file_size - 1u] = 0x27u;
}

int main(void) {
    sprg_image_t image;
    uint32_t node;
    uint8_t sample;

    v2_image();
    assert(sprg_core_open_image("/bin/test.prg", SPRG_ARCH_I386, &image, &node) == SPRG_OK);
    assert(image.version == SPRG_VERSION_V2);
    assert(image.file_size == LARGE_SIZE && image.entry == 0x40000000u);
    assert(open_count == 1u && pin_count == 1u);
    assert(sprg_core_read_image(node, LARGE_SIZE - 1u, &sample, 1u) == SPRG_OK);
    assert(sample == 0x27u);
    assert(sprg_core_read_image(node, 0x100000000ull, &sample, 1u) == SPRG_ERR_TOO_LARGE);
    assert(sprg_core_read_image(node, LARGE_SIZE, &sample, 1u) == SPRG_ERR_IO);
    sprg_core_close_image(node);

    /* A truncated header is an I/O failure, not an invalid argument. */
    file_size = 4;
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_ERR_IO);
    assert(open_count == 0u && pin_count == 0u);
    v2_image();
    put64(24u, ~(uint64_t)0 - 20u);
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_ERR_BAD_HEADER);
    v2_image();
    put64(V2_HEADER_SIZE + 32u, ~(uint64_t)0);
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_ERR_BAD_HEADER);
    v2_image();
    put32(V2_HEADER_SIZE + 4u, SPRG_FLAG_R | SPRG_FLAG_W | SPRG_FLAG_X);
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_ERR_BAD_HEADER);
    v2_image();
    put64(16u, 0x40020000u);
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_ERR_BAD_HEADER);

    memset(bytes, 0, sizeof(bytes));
    memcpy(bytes, "SPRG", 4u);
    file_size = 61u;
    put32(4u, 1u);
    put32(8u, SPRG_ARCH_I386);
    put32(12u, 0x6003cu);
    put32(16u, 28u);
    put32(20u, 1u);
    put32(28u, SPRG_PHDR_LOAD);
    put32(32u, 60u);
    put32(36u, 0x6003cu);
    put32(40u, 1u);
    put32(44u, 5u);
    put32(48u, SPRG_FLAG_R | SPRG_FLAG_W | SPRG_FLAG_X);
    put32(52u, 4096u);
    assert(sprg_core_validate_file("/bin/test.prg", SPRG_ARCH_I386, &image) == SPRG_OK);
    assert(image.version == SPRG_VERSION_V1 && image.segments[0].memsz == 5u);
    assert(open_count == 0u && pin_count == 0u);
    return 0;
}
