#include "devfs.h"
#include "pcspeaker.h"
#include "tty.h"
#include "display.h"
#include "input.h"
#include "module.h"
#include "klog.h"
#include "block_core.h"
#include "swap_storage_core.h"

typedef struct {
    char name[FS_NAME_CAP];
    uint32_t mode, flags;
    devfs_ops_t ops;
    void* ctx;
} device_t;

static device_t devices[DEVFS_CAP];
static uint32_t count;

int devfs_lookup(const char* name) {
    uint32_t i, j;
    if (!name) return -1;
    for (i = 0u; i < count; ++i) {
        for (j = 0u; devices[i].name[j] && devices[i].name[j] == name[j]; ++j) {}
        if (!devices[i].name[j] && !name[j]) return (int)i;
    }
    return -1;
}

int devfs_register(const char* name, uint32_t mode, uint32_t flags,
                   const devfs_ops_t* ops, void* ctx) {
    uint32_t n = 0u, i;
    device_t* d;
    if (!name || !ops || (!ops->read && !ops->write) || count >= DEVFS_CAP ||
        (mode != DEVFS_CHAR && mode != DEVFS_BLOCK) || devfs_lookup(name) >= 0)
        return FS_ERR_INVALID;
    while (name[n]) {
        if (name[n] == '/' || n + 1u >= FS_NAME_CAP) return FS_ERR_INVALID;
        ++n;
    }
    if (!n || (name[0] == '.' && (n == 1u || (n == 2u && name[1] == '.'))))
        return FS_ERR_INVALID;
    d = &devices[count];
    for (i = 0u; i <= n; ++i) d->name[i] = name[i];
    d->mode = mode; d->flags = flags; d->ops = *ops; d->ctx = ctx;
    return (int)count++;
}

const char* devfs_name(uint32_t id) { return id < count ? devices[id].name : 0; }
uint32_t devfs_count(void) { return count; }
int devfs_is_terminal(uint32_t id) {
    return id < count && (devices[id].flags & DEVFS_TERMINAL) != 0u;
}

int devfs_is_serial_terminal(uint32_t id) {
    return id < count && (devices[id].flags & DEVFS_SERIAL_TERMINAL) != 0u;
}

int devfs_open(uint32_t id, uint32_t flags) {
    uint32_t access = flags & FS_O_RDWR;
    if (id >= count) return FS_ERR_NOT_FOUND;
    if (access != FS_O_RDONLY && access != FS_O_WRONLY && access != FS_O_RDWR)
        return FS_ERR_INVALID;
    if ((access & FS_O_RDONLY) && !devices[id].ops.read) return FS_ERR_INVALID;
    if ((access & FS_O_WRONLY) && !devices[id].ops.write) return FS_ERR_READ_ONLY;
    return FS_OK;
}
int devfs_size(uint32_t id, uint32_t* size) {
    if (id >= count || !size) return FS_ERR_INVALID;
    *size = 0u;
    return devices[id].ops.size ? devices[id].ops.size(devices[id].ctx, size) : FS_OK;
}
int devfs_stat(uint32_t id, fs_stat_t* st) {
    if (id >= count || !st) return FS_ERR_NOT_FOUND;
    st->mode = devices[id].mode;
    return devfs_size(id, &st->size);
}
int devfs_read(uint32_t id, uint32_t offset, char* out, uint32_t cap, uint32_t* got) {
    if (!got || (!out && cap)) return FS_ERR_INVALID;
    *got = 0u;
    if (id >= count) return FS_ERR_NOT_FOUND;
    if (!devices[id].ops.read) return FS_ERR_INVALID;
    if (!cap) return FS_OK;
    return devices[id].ops.read(devices[id].ctx, offset, out, cap, got);
}
int devfs_write(uint32_t id, uint32_t offset, const char* data, uint32_t len, uint32_t* written) {
    if (!written || (!data && len)) return FS_ERR_INVALID;
    *written = 0u;
    if (id >= count) return FS_ERR_NOT_FOUND;
    if (!devices[id].ops.write) return FS_ERR_READ_ONLY;
    if (!len) return FS_OK;
    return devices[id].ops.write(devices[id].ctx, offset, data, len, written);
}

static int null_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    (void)ctx; (void)off; (void)out; (void)cap; *got = 0u; return FS_OK;
}
static int zero_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    uint32_t i; (void)ctx; (void)off;
    for (i = 0u; i < cap; ++i) out[i] = 0;
    *got = cap; return FS_OK;
}
static int discard_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    (void)ctx; (void)off; (void)data; *n = len; return FS_OK;
}
static int tty_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    int rc; (void)ctx; (void)off;
    rc = tty_readline(out, cap);
    if (rc < 0) return FS_ERR_INVALID;
    *got = (uint32_t)rc; return FS_OK;
}
static int tty_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    uint32_t i; (void)ctx; (void)off;
    for (i = 0u; i < len; ++i) tty_putc(data[i]);
    *n = len; return FS_OK;
}
static int vga_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    uint32_t i; (void)ctx; (void)off;
    for (i = 0u; i < len; ++i) display_device_putc(data[i]);
    *n = len; return FS_OK;
}
static int serial_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    uint32_t i; (void)ctx; (void)off;
    for (i = 0u; i < len; ++i) smod_serial_write(data[i]);
    *n = len; return FS_OK;
}
static int serial_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    int ch; (void)ctx; (void)off;
    while (*got < cap && (ch = smod_serial_read()) >= 0)
        out[(*got)++] = (char)ch;
    return FS_OK;
}
static int keyboard_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    int key; (void)ctx; (void)off;
    input_poll();
    while (*got < cap && (key = input_take_key()) != KEY_NONE)
        out[(*got)++] = (char)key;
    return FS_OK;
}
static int kmsg_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    char line[96]; uint32_t pos = 0u;
    (void)ctx; (void)off;
    while (pos < len) {
        uint32_t i = 0u;
        while (pos < len && i + 1u < sizeof(line)) {
            char ch = data[pos++];
            if (ch == '\n' || ch == '\r') break;
            line[i++] = ch;
        }
        line[i] = 0;
        if (i) klog_info("kmsg", line);
    }
    *n = len; return FS_OK;
}
static void two(char* out, uint32_t value) {
    out[0] = (char)('0' + (value / 10u) % 10u);
    out[1] = (char)('0' + value % 10u);
}
static int rtc_size(void* ctx, uint32_t* size) {
    (void)ctx; *size = 20u; return FS_OK;
}
static int rtc_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    smod_clock_time_t t; char stamp[] = "0000-00-00 00:00:00\n";
    (void)ctx;
    if (off >= 20u) return FS_OK;
    if (smod_rtc_read(&t) != 0) return FS_ERR_INVALID;
    two(stamp, t.year / 100u); two(stamp + 2, t.year % 100u);
    two(stamp + 5, t.month); two(stamp + 8, t.day);
    two(stamp + 11, t.hour); two(stamp + 14, t.minute); two(stamp + 17, t.second);
    while (*got < cap && off < 20u) out[(*got)++] = stamp[off++];
    return FS_OK;
}
static uint32_t disk_visible_sectors;

static int disk_size(void* ctx, uint32_t* size) {
    block_device_t* d = (block_device_t*)ctx;
    uint32_t sectors;
    if (!d || d->sector_size != 512u) return FS_ERR_INVALID;
    sectors = d == block_core_get_root_device() ? disk_visible_sectors : d->sector_count;
    if (sectors > 0xffffffffu / 512u) return FS_ERR_INVALID;
    *size = sectors * 512u;
    return FS_OK;
}
static int disk_read(void* ctx, uint32_t off, char* out, uint32_t cap, uint32_t* got) {
    block_device_t* d = (block_device_t*)ctx;
    uint8_t sector[512]; uint32_t size;
    int rc = disk_size(ctx, &size);
    if (rc != FS_OK) return rc;
    while (*got < cap && off < size) {
        uint32_t pos = off % 512u, i = 0u;
        rc = block_core_read(d, off / 512u, 1u, sector);
        if (rc != FS_OK) return rc;
        while (*got < cap && pos + i < 512u && off < size) {
            out[(*got)++] = (char)sector[pos + i++]; ++off;
        }
    }
    return FS_OK;
}
/* Two-byte little-endian frequency in Hz; zero stops playback. */
static int speaker_write(void* ctx, uint32_t off, const char* data, uint32_t len, uint32_t* n) {
    uint32_t hz;
    (void)ctx; (void)off;
    if (len != 2u) return FS_ERR_INVALID;
    hz = (uint32_t)(uint8_t)data[0] | ((uint32_t)(uint8_t)data[1] << 8);
    if (pcspeaker_play(hz) < 0) return FS_ERR_INVALID;
    *n = 2u;
    return FS_OK;
}
static const devfs_ops_t speaker_ops = {0, speaker_write, 0};
static const devfs_ops_t null_ops = {null_read, discard_write, 0};
static const devfs_ops_t zero_ops = {zero_read, discard_write, 0};
static const devfs_ops_t tty_ops = {tty_read, tty_write, 0};
static const devfs_ops_t tty_out_ops = {0, tty_write, 0};
static const devfs_ops_t vga_ops = {0, vga_write, 0};
static const devfs_ops_t serial_ops = {serial_read, serial_write, 0};
static const devfs_ops_t serial_out_ops = {0, serial_write, 0};
static const devfs_ops_t keyboard_ops = {keyboard_read, 0, 0};
static const devfs_ops_t local_ops = {tty_read, vga_write, 0};
static const devfs_ops_t kmsg_ops = {0, kmsg_write, 0};
static const devfs_ops_t rtc_ops = {rtc_read, 0, rtc_size};
static const devfs_ops_t disk_ops = {disk_read, 0, disk_size};

void devfs_init(void) {
    smod_clock_time_t t;
    block_device_t* d = block_core_get_root_device();
    int display = display_has_driver(), serial = smod_serial_available();
    int input = input_has_driver(), rx = smod_serial_rx_available();
    (void)devfs_register("pcspeaker", DEVFS_CHAR, 0u, &speaker_ops, 0);
    (void)devfs_register("null", DEVFS_CHAR, 0u, &null_ops, 0);
    (void)devfs_register("zero", DEVFS_CHAR, 0u, &zero_ops, 0);
    (void)devfs_register("kmsg", DEVFS_CHAR, 0u, &kmsg_ops, 0);
    if (display) {
        const devfs_ops_t* ops = input ? &tty_ops : &tty_out_ops;
        (void)devfs_register("tty", DEVFS_CHAR, DEVFS_TERMINAL, ops, 0);
        (void)devfs_register("console", DEVFS_CHAR, DEVFS_TERMINAL, ops, 0);
    }
    if (display) (void)devfs_register("vga0", DEVFS_CHAR, 0u, &vga_ops, 0);
    if (display) (void)devfs_register("tty1", DEVFS_CHAR, DEVFS_TERMINAL, input ? &local_ops : &vga_ops, 0);
    if (serial) (void)devfs_register("ttyS0", DEVFS_CHAR, DEVFS_TERMINAL | DEVFS_SERIAL_TERMINAL, rx ? &serial_ops : &serial_out_ops, 0);
    if (input) (void)devfs_register("kbd0", DEVFS_CHAR, 0u, &keyboard_ops, 0);
    if (smod_rtc_read(&t) == 0) (void)devfs_register("rtc0", DEVFS_CHAR, 0u, &rtc_ops, 0);
    /* Mounted boot media: raw reads only, to avoid corrupting its filesystem. */
    disk_visible_sectors = swap_storage_visible_sectors(d);
    if (d && d->read && d->sector_size == 512u && disk_visible_sectors &&
        disk_visible_sectors <= 0xffffffffu / 512u)
        (void)devfs_register(d->write ? "fd0" : "ram0", DEVFS_BLOCK, 0u, &disk_ops, d);
    /* The current byte-offset ABI cannot represent disks >= 4 GiB.
     * Their sector devices remain available to the kernel and /proc. */
    block_device_t* floppy = block_core_find_device("fd0");
    for (uint32_t i = 0u; i < block_core_device_count(); ++i) {
        const char* name;
        block_device_t* dev = block_core_device_at(i, &name);
        uint32_t size;
        if ((dev == floppy && d && d->write) || dev == d) continue;
        if (disk_size(dev, &size) == FS_OK && size)
            (void)devfs_register(name, DEVFS_BLOCK, 0u, &disk_ops, dev);
    }
}
