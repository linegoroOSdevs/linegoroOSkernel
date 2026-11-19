#include "vfs.h"

#include <stdbool.h>

#define VFS_MAX_NODES 32
#define VFS_MAX_OPEN_FILES 256
#define VFS_MAX_NAME 31
#define VFS_MAX_PATH VFS_PATH_MAX
#define VFS_FILE_CAPACITY VFS_FILE_MAX_SIZE
#define VFS_STORAGE_CAPACITY LINEFS_STORAGE_CAPACITY

enum vfs_node_type {
    VFS_NODE_DIRECTORY,
    VFS_NODE_FILE,
    VFS_NODE_DEVICE
};

struct vfs_node {
    bool used;
    enum vfs_node_type type;
    unsigned int parent;
    char name[VFS_MAX_NAME + 1];
    size_t size;
    size_t storage_offset;
    size_t storage_capacity;
    uint32_t mode;
    const struct vfs_node_ops *ops;
    void *context;
};

struct vfs_open_file {
    bool used;
    unsigned int description;
    unsigned int descriptor_flags;
};

struct vfs_open_description {
    bool used;
    unsigned int node;
    unsigned int flags;
    size_t offset;
    unsigned int references;
};

static struct vfs_node nodes[VFS_MAX_NODES];
static struct vfs_open_file open_files[VFS_MAX_OPEN_FILES];
static struct vfs_open_description open_descriptions[VFS_MAX_OPEN_FILES];
static unsigned char file_storage[VFS_STORAGE_CAPACITY];
static size_t file_storage_used;
static char current_directory[VFS_MAX_PATH] = "/";

static struct vfs_open_description *description_for_fd(int fd)
{
    if (fd < 0 || (unsigned int)fd >= VFS_MAX_OPEN_FILES ||
        !open_files[fd].used)
        return 0;
    unsigned int index = open_files[fd].description;
    if (index >= VFS_MAX_OPEN_FILES || !open_descriptions[index].used)
        return 0;
    return &open_descriptions[index];
}

static int string_length(const char *text, size_t limit, size_t *length)
{
    if (text == 0)
        return -1;

    for (size_t i = 0; i < limit; ++i) {
        if (text[i] == '\0') {
            *length = i;
            return 0;
        }
    }

    return -1;
}

static bool segment_matches(const char *name, const char *segment,
                            size_t length)
{
    size_t i = 0;
    while (i < length && name[i] == segment[i])
        ++i;
    return i == length && name[i] == '\0';
}

static int find_child(unsigned int parent, const char *name, size_t length)
{
    for (unsigned int i = 1; i < VFS_MAX_NODES; ++i) {
        if (nodes[i].used && nodes[i].parent == parent &&
            segment_matches(nodes[i].name, name, length))
            return (int)i;
    }
    return -1;
}

static int lookup(const char *path)
{
    size_t path_length;
    if (string_length(path, VFS_MAX_PATH, &path_length) != 0 ||
        path_length == 0 || path[0] != '/')
        return -1;

    unsigned int current = 0;
    size_t position = 1;
    while (position < path_length) {
        while (position < path_length && path[position] == '/')
            ++position;
        if (position == path_length)
            break;

        size_t start = position;
        while (position < path_length && path[position] != '/')
            ++position;
        size_t length = position - start;

        if (nodes[current].type != VFS_NODE_DIRECTORY)
            return -1;
        if (length == 1 && path[start] == '.')
            continue;
        if (length == 2 && path[start] == '.' && path[start + 1] == '.') {
            current = nodes[current].parent;
            continue;
        }
        if (length > VFS_MAX_NAME)
            return -1;

        int child = find_child(current, path + start, length);
        if (child < 0)
            return -1;
        current = (unsigned int)child;
    }

    return (int)current;
}

static int make_absolute_path(const char *path, char *absolute)
{
    size_t path_length;
    if (string_length(path, VFS_MAX_PATH, &path_length) != 0 ||
        path_length == 0)
        return -1;

    if (path[0] == '/') {
        for (size_t i = 0; i <= path_length; ++i)
            absolute[i] = path[i];
        return 0;
    }

    size_t cwd_length;
    if (string_length(current_directory, VFS_MAX_PATH, &cwd_length) != 0)
        return -1;

    size_t separator = cwd_length > 1 ? 1 : 0;
    if (cwd_length + separator + path_length >= VFS_MAX_PATH)
        return -1;

    for (size_t i = 0; i < cwd_length; ++i)
        absolute[i] = current_directory[i];
    if (separator != 0)
        absolute[cwd_length++] = '/';
    for (size_t i = 0; i <= path_length; ++i)
        absolute[cwd_length + i] = path[i];
    return 0;
}

static int create_node(const char *path, enum vfs_node_type type,
                       const struct vfs_node_ops *ops, void *context)
{
    size_t path_length;
    if (string_length(path, VFS_MAX_PATH, &path_length) != 0 ||
        path_length == 0 || path[0] != '/')
        return -1;

    char normalized[VFS_MAX_PATH];
    for (size_t i = 0; i <= path_length; ++i)
        normalized[i] = path[i];
    while (path_length > 1 && normalized[path_length - 1] == '/')
        normalized[--path_length] = '\0';
    if (path_length == 1)
        return -1;

    size_t leaf_start = path_length;
    while (leaf_start > 0 && normalized[leaf_start - 1] != '/')
        --leaf_start;
    size_t leaf_length = path_length - leaf_start;
    if (leaf_length == 0 || leaf_length > VFS_MAX_NAME)
        return -1;

    char parent_path[VFS_MAX_PATH];
    size_t parent_length = leaf_start == 1 ? 1 : leaf_start - 1;
    for (size_t i = 0; i < parent_length; ++i)
        parent_path[i] = normalized[i];
    parent_path[parent_length] = '\0';

    int parent = lookup(parent_path);
    if (parent < 0 || nodes[parent].type != VFS_NODE_DIRECTORY ||
        find_child((unsigned int)parent, normalized + leaf_start,
                   leaf_length) >= 0)
        return -1;

    unsigned int free_node = VFS_MAX_NODES;
    for (unsigned int i = 1; i < VFS_MAX_NODES; ++i) {
        if (!nodes[i].used) {
            free_node = i;
            break;
        }
    }
    if (free_node == VFS_MAX_NODES)
        return -1;

    struct vfs_node *node = &nodes[free_node];
    node->used = true;
    node->type = type;
    node->parent = (unsigned int)parent;
    node->size = 0;
    node->storage_offset = 0;
    node->storage_capacity = 0;
    node->mode = type == VFS_NODE_DIRECTORY ? 0755 :
                 type == VFS_NODE_DEVICE ? 0666 : 0644;
    node->ops = ops;
    node->context = context;
    for (size_t i = 0; i < leaf_length; ++i)
        node->name[i] = normalized[leaf_start + i];
    node->name[leaf_length] = '\0';
    return (int)free_node;
}

int vfs_init(void)
{
    file_storage_used = 0;
    for (unsigned int i = 0; i < VFS_MAX_NODES; ++i)
        nodes[i].used = false;
    for (unsigned int i = 0; i < VFS_MAX_OPEN_FILES; ++i)
        open_files[i].used = false;
    for (unsigned int i = 0; i < VFS_MAX_OPEN_FILES; ++i)
        open_descriptions[i].used = false;

    nodes[0].used = true;
    nodes[0].type = VFS_NODE_DIRECTORY;
    nodes[0].parent = 0;
    nodes[0].mode = 0755;
    nodes[0].name[0] = '/';
    nodes[0].name[1] = '\0';
    current_directory[0] = '/';
    current_directory[1] = '\0';

    if (vfs_mkdir("/dev") != 0 ||
        vfs_mkdir("/bin") != 0 ||
        vfs_mkdir("/etc") != 0 ||
        vfs_mkdir("/tmp") != 0 ||
        vfs_mkdir("/proc") != 0 ||
        vfs_mkdir("/home") != 0 ||
        vfs_mkdir("/root") != 0 ||
        vfs_mkdir("/usr") != 0 ||
        vfs_mkdir("/var") != 0 ||
        vfs_mkdir("/usr/bin") != 0 ||
        vfs_mkdir("/var/tmp") != 0)
        return -1;

    return 0;
}

static int reserve_file_storage(struct vfs_node *node, size_t required)
{
    if (required > VFS_FILE_CAPACITY)
        return -1;
    if (required <= node->storage_capacity)
        return 0;

    size_t new_capacity = node->storage_capacity;
    if (new_capacity == 0)
        new_capacity = 4096;
    while (new_capacity < required) {
        if (new_capacity > VFS_FILE_CAPACITY / 2) {
            new_capacity = VFS_FILE_CAPACITY;
            break;
        }
        new_capacity *= 2;
    }

    size_t aligned_used = (file_storage_used + 15u) & ~(size_t)15u;
    if (aligned_used > VFS_STORAGE_CAPACITY ||
        new_capacity > VFS_STORAGE_CAPACITY - aligned_used)
        return -1;

    size_t new_offset = aligned_used;
    file_storage_used = aligned_used + new_capacity;
    for (size_t i = 0; i < node->size; ++i)
        file_storage[new_offset + i] =
            file_storage[node->storage_offset + i];
    node->storage_offset = new_offset;
    node->storage_capacity = new_capacity;
    return 0;
}

int vfs_mkdir(const char *path)
{
    return create_node(path, VFS_NODE_DIRECTORY, 0, 0) < 0 ? -1 : 0;
}

int vfs_create(const char *path)
{
    return create_node(path, VFS_NODE_FILE, 0, 0) < 0 ? -1 : 0;
}

int vfs_register_device(const char *path, const struct vfs_node_ops *ops,
                        void *context)
{
    if (ops == 0 || (ops->read == 0 && ops->write == 0))
        return -1;
    return create_node(path, VFS_NODE_DEVICE, ops, context) < 0 ? -1 : 0;
}

int vfs_open(const char *path, unsigned int flags)
{
    const unsigned int valid_flags = VFS_OPEN_READ | VFS_OPEN_WRITE |
                                     VFS_OPEN_CREATE | VFS_OPEN_TRUNCATE |
                                     VFS_OPEN_APPEND | VFS_OPEN_EXCLUSIVE |
                                     VFS_OPEN_CLOEXEC | VFS_OPEN_NONBLOCK;
    if ((flags & ~valid_flags) != 0 ||
        (flags & (VFS_OPEN_READ | VFS_OPEN_WRITE)) == 0 ||
        ((flags & VFS_OPEN_TRUNCATE) != 0 &&
         (flags & VFS_OPEN_WRITE) == 0) ||
        ((flags & VFS_OPEN_APPEND) != 0 &&
         (flags & VFS_OPEN_WRITE) == 0))
        return -1;

    int node_index = lookup(path);
    if (node_index >= 0 &&
        (flags & (VFS_OPEN_CREATE | VFS_OPEN_EXCLUSIVE)) ==
            (VFS_OPEN_CREATE | VFS_OPEN_EXCLUSIVE))
        return -1;
    if (node_index < 0 && (flags & VFS_OPEN_CREATE) != 0) {
        if (vfs_create(path) != 0)
            return -1;
        node_index = lookup(path);
    }
    if (node_index < 0 || nodes[node_index].type == VFS_NODE_DIRECTORY)
        return -1;
    if ((flags & VFS_OPEN_TRUNCATE) != 0 &&
        nodes[node_index].type != VFS_NODE_FILE)
        return -1;

    unsigned int fd;
    for (fd = 0; fd < VFS_MAX_OPEN_FILES; ++fd) {
        if (!open_files[fd].used)
            break;
    }
    if (fd == VFS_MAX_OPEN_FILES)
        return -1;

    unsigned int description_index;
    for (description_index = 0;
         description_index < VFS_MAX_OPEN_FILES;
         ++description_index) {
        if (!open_descriptions[description_index].used)
            break;
    }
    if (description_index == VFS_MAX_OPEN_FILES)
        return -1;

    struct vfs_open_file *file = &open_files[fd];
    file->used = true;
    file->description = description_index;
    file->descriptor_flags = (flags & VFS_OPEN_CLOEXEC) != 0 ? 1u : 0u;

    struct vfs_open_description *description =
        &open_descriptions[description_index];
    description->used = true;
    description->node = (unsigned int)node_index;
    description->flags = flags & ~VFS_OPEN_CLOEXEC;
    description->offset = 0;
    description->references = 1;
    if (nodes[node_index].type == VFS_NODE_FILE &&
        (flags & VFS_OPEN_TRUNCATE) != 0)
        nodes[node_index].size = 0;
    if (nodes[node_index].type == VFS_NODE_FILE &&
        (flags & VFS_OPEN_APPEND) != 0)
        description->offset = nodes[node_index].size;

    return (int)fd;
}

int vfs_open_path(const char *path, unsigned int flags)
{
    char absolute[VFS_MAX_PATH];
    if (make_absolute_path(path, absolute) != 0)
        return -1;
    return vfs_open(absolute, flags);
}

long vfs_read(int fd, void *buffer, size_t count)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0 ||
        (file->flags & VFS_OPEN_READ) == 0 ||
        (count != 0 && buffer == 0))
        return -1;
    if (count == 0)
        return 0;

    struct vfs_node *node = &nodes[file->node];
    if (node->type == VFS_NODE_DEVICE) {
        if ((file->flags & VFS_OPEN_NONBLOCK) != 0)
            return -11;
        if (node->ops == 0 || node->ops->read == 0)
            return -1;
        long result = node->ops->read(node->context, file->offset,
                                      buffer, count);
        if (result > (long)count)
            return -1;
        if (result > 0)
            file->offset += (size_t)result;
        return result;
    }

    if (file->offset >= node->size)
        return 0;
    size_t available = node->size - file->offset;
    size_t bytes = count < available ? count : available;
    unsigned char *destination = (unsigned char *)buffer;
    for (size_t i = 0; i < bytes; ++i)
        destination[i] =
            file_storage[node->storage_offset + file->offset + i];
    file->offset += bytes;
    return (long)bytes;
}

long vfs_write(int fd, const void *buffer, size_t count)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0 ||
        (file->flags & VFS_OPEN_WRITE) == 0 ||
        (count != 0 && buffer == 0))
        return -1;
    if (count == 0)
        return 0;

    struct vfs_node *node = &nodes[file->node];
    if (node->type == VFS_NODE_DEVICE) {
        if (node->ops == 0 || node->ops->write == 0)
            return -1;
        long result = node->ops->write(node->context, file->offset,
                                       buffer, count);
        if (result > (long)count)
            return -1;
        if (result > 0)
            file->offset += (size_t)result;
        return result;
    }

    if ((file->flags & VFS_OPEN_APPEND) != 0)
        file->offset = node->size;
    if (file->offset > VFS_FILE_CAPACITY)
        return -1;
    size_t available = VFS_FILE_CAPACITY - file->offset;
    size_t bytes = count < available ? count : available;
    if (bytes == 0)
        return 0;
    if (reserve_file_storage(node, file->offset + bytes) != 0)
        return -1;

    const unsigned char *source = (const unsigned char *)buffer;
    if (file->offset > node->size) {
        for (size_t i = node->size; i < file->offset; ++i)
            file_storage[node->storage_offset + i] = 0;
    }
    for (size_t i = 0; i < bytes; ++i)
        file_storage[node->storage_offset + file->offset + i] = source[i];
    file->offset += bytes;
    if (file->offset > node->size)
        node->size = file->offset;
    return (long)bytes;
}

int vfs_seek(int fd, size_t offset)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0)
        return -1;
    struct vfs_node *node = &nodes[file->node];
    if (node->type != VFS_NODE_FILE || offset > VFS_FILE_CAPACITY)
        return -1;
    file->offset = offset;
    return 0;
}

int vfs_get_offset(int fd, size_t *offset)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0 || offset == 0 ||
        nodes[file->node].type != VFS_NODE_FILE)
        return -1;
    *offset = file->offset;
    return 0;
}

int vfs_get_size(int fd, size_t *size)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0 || size == 0)
        return -1;

    struct vfs_node *node = &nodes[file->node];
    if (node->type != VFS_NODE_FILE)
        return -1;
    *size = node->size;
    return 0;
}

int vfs_dup(int fd)
{
    return vfs_dup_min(fd, 0);
}

int vfs_dup_min(int fd, int minimum_fd)
{
    struct vfs_open_description *description = description_for_fd(fd);
    if (description == 0 || minimum_fd < 0 ||
        (unsigned int)minimum_fd >= VFS_MAX_OPEN_FILES)
        return -1;
    for (unsigned int new_fd = (unsigned int)minimum_fd;
         new_fd < VFS_MAX_OPEN_FILES; ++new_fd) {
        if (!open_files[new_fd].used) {
            open_files[new_fd].used = true;
            open_files[new_fd].description =
                open_files[fd].description;
            open_files[new_fd].descriptor_flags = 0;
            ++description->references;
            return (int)new_fd;
        }
    }
    return -1;
}

int vfs_dup2(int old_fd, int new_fd)
{
    struct vfs_open_description *description =
        description_for_fd(old_fd);
    if (description == 0 || new_fd < 0 ||
        (unsigned int)new_fd >= VFS_MAX_OPEN_FILES)
        return -1;
    if (old_fd == new_fd)
        return new_fd;
    if (open_files[new_fd].used && vfs_close(new_fd) != 0)
        return -1;

    open_files[new_fd].used = true;
    open_files[new_fd].description = open_files[old_fd].description;
    open_files[new_fd].descriptor_flags = 0;
    ++description->references;
    return new_fd;
}

int vfs_get_descriptor_flags(int fd, unsigned int *flags)
{
    if (flags == 0 || description_for_fd(fd) == 0)
        return -1;
    *flags = open_files[fd].descriptor_flags;
    return 0;
}

int vfs_set_descriptor_flags(int fd, unsigned int flags)
{
    if ((flags & ~1u) != 0 || description_for_fd(fd) == 0)
        return -1;
    open_files[fd].descriptor_flags = flags;
    return 0;
}

int vfs_get_status_flags(int fd, unsigned int *flags)
{
    struct vfs_open_description *description = description_for_fd(fd);
    if (flags == 0 || description == 0)
        return -1;
    if ((description->flags & (VFS_OPEN_READ | VFS_OPEN_WRITE)) ==
        (VFS_OPEN_READ | VFS_OPEN_WRITE))
        *flags = 2u;
    else if ((description->flags & VFS_OPEN_WRITE) != 0)
        *flags = 1u;
    else
        *flags = 0u;
    if ((description->flags & VFS_OPEN_APPEND) != 0)
        *flags |= 0x400u;
    if ((description->flags & VFS_OPEN_NONBLOCK) != 0)
        *flags |= 0x800u;
    return 0;
}

int vfs_set_status_flags(int fd, unsigned int flags)
{
    struct vfs_open_description *description = description_for_fd(fd);
    if (description == 0 || (flags & ~0xC00u) != 0)
        return -1;
    description->flags &= ~(VFS_OPEN_APPEND | VFS_OPEN_NONBLOCK);
    if ((flags & 0x400u) != 0)
        description->flags |= VFS_OPEN_APPEND;
    if ((flags & 0x800u) != 0)
        description->flags |= VFS_OPEN_NONBLOCK;
    return 0;
}

static int fill_stat(unsigned int node_index, struct vfs_stat *stat)
{
    if (stat == 0 || node_index >= VFS_MAX_NODES ||
        !nodes[node_index].used)
        return -1;

    stat->size = nodes[node_index].size;
    stat->inode = node_index;
    stat->mode = nodes[node_index].mode;
    if (nodes[node_index].type == VFS_NODE_DIRECTORY)
        stat->type = VFS_STAT_DIRECTORY;
    else if (nodes[node_index].type == VFS_NODE_DEVICE)
        stat->type = VFS_STAT_DEVICE;
    else
        stat->type = VFS_STAT_FILE;
    return 0;
}

int vfs_stat_fd(int fd, struct vfs_stat *stat)
{
    struct vfs_open_description *file = description_for_fd(fd);
    if (file == 0)
        return -1;
    return fill_stat(file->node, stat);
}

int vfs_stat_path(const char *path, struct vfs_stat *stat)
{
    char absolute[VFS_MAX_PATH];
    if (make_absolute_path(path, absolute) != 0)
        return -1;
    int node = lookup(absolute);
    if (node < 0)
        return -1;
    return fill_stat((unsigned int)node, stat);
}

int vfs_chmod(const char *path, uint32_t mode)
{
    char absolute[VFS_MAX_PATH];
    if (make_absolute_path(path, absolute) != 0)
        return -1;
    int node = lookup(absolute);
    if (node < 0 || nodes[node].type == VFS_NODE_DEVICE)
        return -1;
    nodes[node].mode = mode & 0777;
    return 0;
}

int vfs_chdir(const char *path)
{
    char absolute[VFS_MAX_PATH];
    if (make_absolute_path(path, absolute) != 0)
        return -1;
    int node = lookup(absolute);
    if (node < 0 || nodes[node].type != VFS_NODE_DIRECTORY)
        return -1;

    size_t length;
    if (string_length(absolute, VFS_MAX_PATH, &length) != 0)
        return -1;
    for (size_t i = 0; i <= length; ++i)
        current_directory[i] = absolute[i];
    return 0;
}

int vfs_getcwd(char *buffer, size_t size)
{
    size_t length;
    if (buffer == 0 ||
        string_length(current_directory, VFS_MAX_PATH, &length) != 0 ||
        size <= length)
        return -1;

    for (size_t i = 0; i <= length; ++i)
        buffer[i] = current_directory[i];
    return (int)(length + 1);
}

int vfs_close(int fd)
{
    struct vfs_open_description *description = description_for_fd(fd);
    if (description == 0)
        return -1;
    open_files[fd].used = false;
    if (--description->references == 0)
        description->used = false;
    return 0;
}
