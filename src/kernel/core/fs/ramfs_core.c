#include "ramfs_core.h"

#define FS_MAX_NODES 64u
#define FS_MAX_CHILDREN 16u
#define RAMFS_DATA_SLOT_CAP 4u
#define RAMFS_DATA_SLOT_SIZE 4096u
#define RAMFS_NO_DATA_SLOT 0xFFFFFFFFu

typedef struct fs_node fs_node_t;

struct fs_node {
    uint8_t used;
    uint8_t type;
    uint16_t exec_pins;
    char name[FS_NAME_CAP];
    fs_node_t* parent;
    fs_node_t* children[FS_MAX_CHILDREN];
    uint32_t child_count;
    uint32_t data_slot;
    uint32_t size;
};

typedef struct {
    uint8_t used;
    char data[RAMFS_DATA_SLOT_SIZE];
} ramfs_data_slot_t;

static fs_node_t g_nodes[FS_MAX_NODES];
static ramfs_data_slot_t g_data_slots[RAMFS_DATA_SLOT_CAP];
static fs_node_t* g_root = 0;
static fs_node_t* g_cwd = 0;
static char g_path_buf[FS_PATH_CAP];
static uint8_t g_dirty = 0u;
static const char g_dot_name[] = ".";
static const char g_dotdot_name[] = "..";

static void fs_memzero(void* ptr, uint32_t size) {
    uint8_t* out = (uint8_t*)ptr;
    uint32_t i;

    for (i = 0u; i < size; ++i) {
        out[i] = 0u;
    }
}

static int fs_streq(const char* a, const char* b) {
    uint32_t i = 0u;

    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        ++i;
    }

    return (int)(a[i] == '\0' && b[i] == '\0');
}

static char fs_lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }

    return c;
}

static int fs_name_eq(const char* stored, const char* requested) {
    uint32_t i = 0u;
    uint32_t alias_len = 0u;

    while (stored[i] != '\0' && requested[i] != '\0') {
        if (fs_lower(stored[i]) != fs_lower(requested[i])) {
            break;
        }
        ++i;
    }

    if (stored[i] == '\0' && requested[i] == '\0') {
        return 1;
    }

    while (stored[alias_len] != '\0' && stored[alias_len] != '~') {
        ++alias_len;
    }

    if (stored[alias_len] != '~' || alias_len == 0u || requested[alias_len] == '\0') {
        return 0;
    }

    i = alias_len + 1u;
    while (stored[i] != '\0') {
        if (stored[i] < '0' || stored[i] > '9') {
            return 0;
        }
        ++i;
    }

    for (i = 0u; i < alias_len; ++i) {
        if (fs_lower(stored[i]) != fs_lower(requested[i])) {
            return 0;
        }
    }

    return 1;
}

static int fs_name_copy(char* dst, const char* src) {
    uint32_t i = 0u;

    if (src[0] == '\0') {
        return FS_ERR_INVALID;
    }

    while (src[i] != '\0') {
        if (src[i] == '/') {
            return FS_ERR_INVALID;
        }

        if (i + 1u >= FS_NAME_CAP) {
            return FS_ERR_INVALID;
        }

        dst[i] = src[i];
        ++i;
    }

    dst[i] = '\0';
    return FS_OK;
}

static fs_node_t* fs_alloc_node(void) {
    uint32_t i;

    for (i = 0u; i < FS_MAX_NODES; ++i) {
        if (g_nodes[i].used == 0u) {
            fs_memzero(&g_nodes[i], (uint32_t)sizeof(g_nodes[i]));
            g_nodes[i].used = 1u;
            g_nodes[i].data_slot = RAMFS_NO_DATA_SLOT;
            return &g_nodes[i];
        }
    }

    return 0;
}

static void ramfs_clear_data_slots(void) {
    fs_memzero(g_data_slots, (uint32_t)sizeof(g_data_slots));
}

static uint32_t ramfs_alloc_data_slot(void) {
    uint32_t i;

    for (i = 0u; i < RAMFS_DATA_SLOT_CAP; ++i) {
        if (g_data_slots[i].used == 0u) {
            fs_memzero(g_data_slots[i].data, RAMFS_DATA_SLOT_SIZE);
            g_data_slots[i].used = 1u;
            return i;
        }
    }

    return RAMFS_NO_DATA_SLOT;
}

static void ramfs_free_data_slot(uint32_t slot) {
    if (slot >= RAMFS_DATA_SLOT_CAP) {
        return;
    }

    fs_memzero(&g_data_slots[slot], (uint32_t)sizeof(g_data_slots[slot]));
}

static char* ramfs_node_data(fs_node_t* node) {
    if (node == 0 || node->data_slot >= RAMFS_DATA_SLOT_CAP || g_data_slots[node->data_slot].used == 0u) {
        return 0;
    }

    return g_data_slots[node->data_slot].data;
}

static int ramfs_ensure_data_slot(fs_node_t* node) {
    uint32_t slot;

    if (node == 0 || node->type != FS_NODE_FILE) {
        return FS_ERR_INVALID;
    }

    if (ramfs_node_data(node) != 0) {
        return FS_OK;
    }

    slot = ramfs_alloc_data_slot();
    if (slot == RAMFS_NO_DATA_SLOT) {
        return FS_ERR_NO_SPACE;
    }

    node->data_slot = slot;
    return FS_OK;
}

static uint32_t fs_node_id(fs_node_t* node) {
    uint32_t i;

    if (node == 0) {
        return 0u;
    }

    for (i = 0u; i < FS_MAX_NODES; ++i) {
        if (&g_nodes[i] == node) {
            return i + 1u;
        }
    }

    return 0u;
}

static fs_node_t* fs_node_from_id(uint32_t node_id) {
    uint32_t index;

    if (node_id == 0u) {
        return 0;
    }

    index = node_id - 1u;
    if (index >= FS_MAX_NODES || g_nodes[index].used == 0u) {
        return 0;
    }

    return &g_nodes[index];
}

static fs_node_t* fs_find_child(fs_node_t* dir, const char* name) {
    uint32_t i;

    if (dir == 0 || dir->type != FS_NODE_DIR) {
        return 0;
    }

    for (i = 0u; i < dir->child_count; ++i) {
        if (fs_name_eq(dir->children[i]->name, name) != 0) {
            return dir->children[i];
        }
    }

    return 0;
}

static int fs_attach_child(fs_node_t* parent, fs_node_t* child) {
    if (parent == 0 || child == 0 || parent->type != FS_NODE_DIR) {
        return FS_ERR_INVALID;
    }

    if (parent->child_count >= FS_MAX_CHILDREN) {
        return FS_ERR_NO_SPACE;
    }

    parent->children[parent->child_count++] = child;
    child->parent = parent;
    return FS_OK;
}

static int fs_create_node(fs_node_t* parent, const char* name, uint8_t type, fs_node_t** out_node) {
    fs_node_t* node;
    int rc;

    if (parent == 0 || parent->type != FS_NODE_DIR) {
        return FS_ERR_NOT_DIR;
    }

    if (fs_find_child(parent, name) != 0) {
        return FS_ERR_EXISTS;
    }

    node = fs_alloc_node();
    if (node == 0) {
        return FS_ERR_NO_SPACE;
    }

    rc = fs_name_copy(node->name, name);
    if (rc != FS_OK) {
        node->used = 0u;
        return rc;
    }

    node->type = type;
    rc = fs_attach_child(parent, node);
    if (rc != FS_OK) {
        node->used = 0u;
        return rc;
    }

    if (out_node != 0) {
        *out_node = node;
    }

    return FS_OK;
}

static int fs_create_bootstrap_dir(fs_node_t* parent, const char* name, fs_node_t** out_dir) {
    return fs_create_node(parent, name, FS_NODE_DIR, out_dir);
}

static int fs_create_bootstrap_file(fs_node_t* parent, const char* name) {
    return fs_create_node(parent, name, FS_NODE_FILE, 0);
}

static int fs_next_segment(const char** io_path, char* segment) {
    uint32_t len = 0u;
    const char* path = *io_path;

    while (*path == '/') {
        ++path;
    }

    if (*path == '\0') {
        *io_path = path;
        segment[0] = '\0';
        return 0;
    }

    while (*path != '\0' && *path != '/') {
        if (len + 1u >= FS_NAME_CAP) {
            return FS_ERR_INVALID;
        }
        segment[len++] = *path;
        ++path;
    }

    segment[len] = '\0';
    *io_path = path;
    return 1;
}

static int fs_resolve_path_from(fs_node_t* start, const char* path, fs_node_t** out_node) {
    fs_node_t* current;
    char segment[FS_NAME_CAP];
    const char* cursor = path;
    int seg_status;

    if (path == 0 || out_node == 0) {
        return FS_ERR_INVALID;
    }

    current = (path[0] == '/') ? g_root : start;
    if (current == 0) {
        return FS_ERR_INVALID;
    }

    if (path[0] == '\0') {
        *out_node = current;
        return FS_OK;
    }

    for (;;) {
        seg_status = fs_next_segment(&cursor, segment);
        if (seg_status < 0) {
            return seg_status;
        }

        if (seg_status == 0) {
            *out_node = current;
            return FS_OK;
        }

        if (fs_streq(segment, ".") != 0) {
            continue;
        }

        if (fs_streq(segment, "..") != 0) {
            if (current->parent != 0) {
                current = current->parent;
            }
            continue;
        }

        if (current->type != FS_NODE_DIR) {
            return FS_ERR_NOT_DIR;
        }

        current = fs_find_child(current, segment);
        if (current == 0) {
            return FS_ERR_NOT_FOUND;
        }
    }
}

static int fs_resolve_path(const char* path, fs_node_t** out_node) {
    return fs_resolve_path_from(g_cwd, path, out_node);
}

static int fs_resolve_parent(const char* path, fs_node_t** out_parent, char* out_name) {
    fs_node_t* current;
    const char* cursor;
    char segment[FS_NAME_CAP];
    int seg_status;
    const char* lookahead;

    if (path == 0 || out_parent == 0 || out_name == 0) {
        return FS_ERR_INVALID;
    }

    current = (path[0] == '/') ? g_root : g_cwd;
    cursor = path;

    for (;;) {
        seg_status = fs_next_segment(&cursor, segment);
        if (seg_status <= 0) {
            return FS_ERR_INVALID;
        }

        lookahead = cursor;
        while (*lookahead == '/') {
            ++lookahead;
        }

        if (*lookahead == '\0') {
            if (fs_streq(segment, ".") != 0 || fs_streq(segment, "..") != 0) {
                return FS_ERR_INVALID;
            }

            *out_parent = current;
            return fs_name_copy(out_name, segment);
        }

        if (fs_streq(segment, ".") != 0) {
            continue;
        }

        if (fs_streq(segment, "..") != 0) {
            if (current->parent != 0) {
                current = current->parent;
            }
            continue;
        }

        current = fs_find_child(current, segment);
        if (current == 0) {
            return FS_ERR_NOT_FOUND;
        }

        if (current->type != FS_NODE_DIR) {
            return FS_ERR_NOT_DIR;
        }
    }
}

int ramfs_core_reset_empty(void) {
    fs_memzero(g_nodes, (uint32_t)sizeof(g_nodes));
    ramfs_clear_data_slots();
    fs_memzero(g_path_buf, FS_PATH_CAP);
    g_dirty = 0u;

    g_root = fs_alloc_node();
    if (g_root == 0) {
        return FS_ERR_NO_SPACE;
    }

    g_root->type = FS_NODE_DIR;
    g_root->name[0] = '\0';
    g_root->parent = 0;
    g_cwd = g_root;
    return FS_OK;
}

int ramfs_core_init(void) {
    /*
     * Minimal fallback root. Do not pre-create /dev, /tmp, /run or /mnt yet;
     * the early System/1 shell does not need them and physical media should
     * expose only its own directory tree.
     */
    return ramfs_core_reset_empty();
}

static int ramfs_core_import_node(const char* path, uint8_t type) {
    fs_node_t* parent = 0;
    fs_node_t* existing = 0;
    char name[FS_NAME_CAP];
    int rc;

    if (path == 0 || path[0] != '/') {
        return FS_ERR_INVALID;
    }

    if (path[1] == '\0') {
        return (type == FS_NODE_DIR) ? FS_OK : FS_ERR_INVALID;
    }

    rc = fs_resolve_parent(path, &parent, name);
    if (rc != FS_OK) {
        return rc;
    }

    existing = fs_find_child(parent, name);
    if (existing != 0) {
        return (existing->type == type) ? FS_OK : FS_ERR_EXISTS;
    }

    return fs_create_node(parent, name, type, 0);
}

int ramfs_core_import_dir(const char* path) {
    return ramfs_core_import_node(path, FS_NODE_DIR);
}

int ramfs_core_import_file(const char* path) {
    return ramfs_core_import_node(path, FS_NODE_FILE);
}

uint8_t ramfs_core_is_dirty(void) {
    return g_dirty;
}

void ramfs_core_clear_dirty(void) {
    g_dirty = 0u;
}

void ramfs_core_get_stats(ramfs_stats_t* out_stats) {
    uint32_t i;

    if (out_stats == 0) {
        return;
    }

    fs_memzero(out_stats, (uint32_t)sizeof(*out_stats));
    out_stats->node_cap = FS_MAX_NODES;
    out_stats->data_slot_cap = RAMFS_DATA_SLOT_CAP;
    out_stats->data_slot_bytes = RAMFS_DATA_SLOT_SIZE;

    for (i = 0u; i < FS_MAX_NODES; ++i) {
        if (g_nodes[i].used == 0u) {
            continue;
        }

        ++out_stats->node_used;
        if (g_nodes[i].type == FS_NODE_DIR) {
            ++out_stats->dir_nodes;
        } else if (g_nodes[i].type == FS_NODE_FILE) {
            ++out_stats->file_nodes;
            out_stats->used_file_bytes += g_nodes[i].size;
        }
    }

    for (i = 0u; i < RAMFS_DATA_SLOT_CAP; ++i) {
        if (g_data_slots[i].used != 0u) {
            ++out_stats->data_slot_used;
        }
    }

    out_stats->reserved_file_bytes = out_stats->data_slot_used * RAMFS_DATA_SLOT_SIZE;
}

const char* ramfs_core_get_cwd_path(void) {
    fs_node_t* chain[FS_PATH_CAP / 2u];
    uint32_t depth = 0u;
    uint32_t pos = 0u;
    uint32_t i;

    if (g_cwd == 0) {
        return "/";
    }

    if (g_cwd == g_root) {
        g_path_buf[0] = '/';
        g_path_buf[1] = '\0';
        return g_path_buf;
    }

    fs_memzero(g_path_buf, FS_PATH_CAP);

    while (g_cwd != 0 && depth < (FS_PATH_CAP / 2u)) {
        chain[depth] = (depth == 0u) ? g_cwd : chain[depth - 1u]->parent;
        ++depth;

        if (chain[depth - 1u] == g_root) {
            break;
        }

        if (depth >= (FS_PATH_CAP / 2u)) {
            break;
        }
    }

    for (i = depth; i > 0u; --i) {
        fs_node_t* node = chain[i - 1u];
        uint32_t j = 0u;

        if (node == g_root) {
            continue;
        }

        if (pos + 1u >= FS_PATH_CAP) {
            break;
        }

        g_path_buf[pos++] = '/';
        while (node->name[j] != '\0') {
            if (pos + 1u >= FS_PATH_CAP) {
                break;
            }
            g_path_buf[pos++] = node->name[j++];
        }
    }

    if (pos == 0u) {
        g_path_buf[pos++] = '/';
    }

    g_path_buf[pos] = '\0';
    return g_path_buf;
}

int ramfs_core_change_dir(const char* path) {
    fs_node_t* node = 0;
    int rc;

    rc = fs_resolve_path(path, &node);
    if (rc != FS_OK) {
        return rc;
    }

    if (node->type != FS_NODE_DIR) {
        return FS_ERR_NOT_DIR;
    }

    g_cwd = node;
    return FS_OK;
}

int ramfs_core_make_dir(const char* path) {
    fs_node_t* parent = 0;
    char name[FS_NAME_CAP];
    int rc;

    rc = fs_resolve_parent(path, &parent, name);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fs_create_node(parent, name, FS_NODE_DIR, 0);
    if (rc == FS_OK) {
        g_dirty = 1u;
    }

    return rc;
}

int ramfs_core_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* out_count) {
    fs_node_t* dir = 0;
    uint32_t i;
    uint32_t pos = 0u;
    uint32_t special_count = 0u;
    int rc;

    if (entries == 0 || out_count == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_resolve_path((path == 0) ? "" : path, &dir);
    if (rc != FS_OK) {
        return rc;
    }

    if (dir->type != FS_NODE_DIR) {
        return FS_ERR_NOT_DIR;
    }

    if (dir != g_root) {
        special_count = 2u;
    }

    *out_count = dir->child_count + special_count;
    if (cap < *out_count) {
        return FS_ERR_NO_SPACE;
    }

    if (dir != g_root) {
        entries[pos].name = g_dot_name;
        entries[pos].type = FS_NODE_DIR;
        ++pos;
        entries[pos].name = g_dotdot_name;
        entries[pos].type = FS_NODE_DIR;
        ++pos;
    }

    for (i = 0u; i < dir->child_count; ++i) {
        entries[pos].name = dir->children[i]->name;
        entries[pos].type = dir->children[i]->type;
        ++pos;
    }

    return FS_OK;
}

int ramfs_core_read_file(const char* path, char* buffer, uint32_t cap, uint32_t* out_size) {
    fs_node_t* node = 0;
    char* data;
    uint32_t i;
    int rc;

    if (path == 0 || buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_resolve_path(path, &node);
    if (rc != FS_OK) {
        return rc;
    }

    if (node->type != FS_NODE_FILE) {
        return FS_ERR_NOT_DIR;
    }

    *out_size = node->size;
    if (cap < node->size) {
        return FS_ERR_NO_SPACE;
    }

    data = ramfs_node_data(node);
    if (node->size > 0u && data == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < node->size; ++i) {
        buffer[i] = data[i];
    }

    return FS_OK;
}

int ramfs_core_open(const char* path, uint32_t flags, uint32_t* out_node_id) {
    fs_node_t* node = 0;
    int rc;

    if (path == 0 || out_node_id == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_resolve_path(path, &node);
    if (rc == FS_ERR_NOT_FOUND && (flags & FS_O_CREAT) != 0u) {
        fs_node_t* parent = 0;
        char name[FS_NAME_CAP];

        rc = fs_resolve_parent(path, &parent, name);
        if (rc != FS_OK) {
            return rc;
        }

        rc = fs_create_node(parent, name, FS_NODE_FILE, &node);
        if (rc != FS_OK) {
            return rc;
        }

        g_dirty = 1u;
    } else if (rc != FS_OK) {
        return rc;
    }

    if (node->type != FS_NODE_FILE) {
        return FS_ERR_NOT_DIR;
    }

    if ((flags & FS_O_TRUNC) != 0u) {
        if (node->exec_pins) return FS_ERR_ACCESS;
        if ((flags & FS_O_WRONLY) == 0u) {
            return FS_ERR_INVALID;
        }
        if (node->data_slot != RAMFS_NO_DATA_SLOT) {
            ramfs_free_data_slot(node->data_slot);
            node->data_slot = RAMFS_NO_DATA_SLOT;
        }
        node->size = 0u;
        g_dirty = 1u;
    }

    *out_node_id = fs_node_id(node);
    if (*out_node_id == 0u) {
        return FS_ERR_INVALID;
    }

    return FS_OK;
}

int ramfs_core_read(uint32_t node_id, uint32_t offset, char* buffer, uint32_t cap, uint32_t* out_size) {
    fs_node_t* node = fs_node_from_id(node_id);
    char* data;
    uint32_t available;
    uint32_t count;
    uint32_t i;

    if (node == 0 || buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    if (node->type != FS_NODE_FILE) {
        return FS_ERR_NOT_DIR;
    }

    if (offset >= node->size) {
        *out_size = 0u;
        return FS_OK;
    }

    available = node->size - offset;
    count = (available < cap) ? available : cap;
    data = ramfs_node_data(node);
    if (data == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < count; ++i) {
        buffer[i] = data[offset + i];
    }

    *out_size = count;
    return FS_OK;
}

int ramfs_core_write(uint32_t node_id, uint32_t offset, const char* buffer, uint32_t size, uint32_t* out_written) {
    fs_node_t* node = fs_node_from_id(node_id);
    char* data;
    uint32_t i;
    int rc;

    if (node == 0 || out_written == 0 || (size > 0u && buffer == 0)) {
        return FS_ERR_INVALID;
    }

    if (node->type != FS_NODE_FILE) {
        return FS_ERR_NOT_DIR;
    }
    if (node->exec_pins) return FS_ERR_ACCESS;

    if (offset > RAMFS_DATA_SLOT_SIZE || size > (RAMFS_DATA_SLOT_SIZE - offset)) {
        return FS_ERR_NO_SPACE;
    }

    if (size == 0u) {
        *out_written = 0u;
        return FS_OK;
    }

    rc = ramfs_ensure_data_slot(node);
    if (rc != FS_OK) {
        return rc;
    }

    data = ramfs_node_data(node);
    if (data == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < size; ++i) {
        data[offset + i] = buffer[i];
    }

    if (offset + size > node->size) {
        node->size = offset + size;
    }

    *out_written = size;
    g_dirty = 1u;
    return FS_OK;
}

int ramfs_core_size(uint32_t node_id, uint32_t* out_size) {
    fs_node_t* node = fs_node_from_id(node_id);

    if (node == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    if (node->type != FS_NODE_FILE) {
        return FS_ERR_NOT_DIR;
    }

    *out_size = node->size;
    return FS_OK;
}

int ramfs_core_close(uint32_t node_id) {
    return (fs_node_from_id(node_id) == 0) ? FS_ERR_INVALID : FS_OK;
}

int ramfs_core_pin_exec(uint32_t node_id) {
    fs_node_t* node = fs_node_from_id(node_id);

    if (!node || node->type != FS_NODE_FILE || node->exec_pins == 0xffffu) return FS_ERR_INVALID;
    ++node->exec_pins;
    return FS_OK;
}

void ramfs_core_unpin_exec(uint32_t node_id) {
    fs_node_t* node = fs_node_from_id(node_id);
    if (node && node->exec_pins) --node->exec_pins;
}

static int ramfs_fill_stat(fs_node_t* node, fs_stat_t* out_stat) {
    if (node == 0 || out_stat == 0) {
        return FS_ERR_INVALID;
    }

    out_stat->mode = (node->type == FS_NODE_DIR) ? FS_MODE_DIR : FS_MODE_FILE;
    out_stat->size = (node->type == FS_NODE_FILE) ? node->size : 0u;
    return FS_OK;
}

static int ramfs_core_stat(const char* path, fs_stat_t* out_stat) {
    fs_node_t* node = 0;
    int rc;

    if (path == 0 || out_stat == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_resolve_path(path, &node);
    if (rc != FS_OK) {
        return rc;
    }

    return ramfs_fill_stat(node, out_stat);
}

static int ramfs_core_fstat(uint32_t node_id, fs_stat_t* out_stat) {
    return ramfs_fill_stat(fs_node_from_id(node_id), out_stat);
}

int ramfs_core_unlink(const char* path) {
    fs_node_t* node = 0;
    fs_node_t* parent;
    uint32_t i;
    int rc;

    if (path == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_resolve_path(path, &node);
    if (rc != FS_OK) {
        return rc;
    }

    if (node == g_root || node->type == FS_NODE_DIR) {
        return FS_ERR_IS_DIR;
    }
    if (node->exec_pins) return FS_ERR_ACCESS;

    parent = node->parent;
    if (parent == 0 || parent->type != FS_NODE_DIR) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < parent->child_count; ++i) {
        if (parent->children[i] == node) {
            uint32_t j;
            for (j = i + 1u; j < parent->child_count; ++j) {
                parent->children[j - 1u] = parent->children[j];
            }
            parent->children[parent->child_count - 1u] = 0;
            parent->child_count--;
            if (node->data_slot != RAMFS_NO_DATA_SLOT) {
                ramfs_free_data_slot(node->data_slot);
            }
            fs_memzero(node, sizeof(*node));
            g_dirty = 1u;
            return FS_OK;
        }
    }

    return FS_ERR_INVALID;
}

/* Remove an empty RAMFS directory; never detach the cwd or root. */
int ramfs_core_rmdir(const char* path) {
    fs_node_t* node = 0;
    fs_node_t* parent;
    uint32_t i;
    int rc = fs_resolve_path(path, &node);
    if (rc != FS_OK) return rc;
    if (!node || node == g_root || node == g_cwd ||
        node->type != FS_NODE_DIR) return FS_ERR_INVALID;
    if (node->child_count != 0u) return FS_ERR_NOT_EMPTY;
    parent = node->parent;
    if (!parent) return FS_ERR_INVALID;
    for (i = 0u; i < parent->child_count; ++i) {
        if (parent->children[i] == node) {
            uint32_t j;
            for (j = i + 1u; j < parent->child_count; ++j)
                parent->children[j - 1u] = parent->children[j];
            parent->children[--parent->child_count] = 0;
            fs_memzero(node, sizeof(*node));
            g_dirty = 1u;
            return FS_OK;
        }
    }
    return FS_ERR_INVALID;
}

static int ramfs_core_driver_init(void) {
    return (g_root == 0) ? FS_ERR_INVALID : FS_OK;
}

static const vfs_driver_t g_ramfs_driver = {
    ramfs_core_driver_init,
    ramfs_core_get_cwd_path,
    ramfs_core_change_dir,
    ramfs_core_make_dir,
    ramfs_core_list_dir,
    ramfs_core_read_file,
    ramfs_core_open,
    ramfs_core_read,
    ramfs_core_write,
    ramfs_core_size,
    ramfs_core_close,
    ramfs_core_stat,
    ramfs_core_fstat,
    ramfs_core_unlink,
    ramfs_core_rmdir
};

const vfs_driver_t* ramfs_core_driver(void) {
    return &g_ramfs_driver;
}
