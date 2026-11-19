#ifndef VFS_H
#define VFS_H

#include <stddef.h>
#include <stdint.h>

#define LINEFS_NAME "LINEFS"
#define LINEFS_VERSION 1u
#define LINEFS_STORAGE_CAPACITY (8u * 1024u * 1024u)

#define VFS_OPEN_READ     0x01u
#define VFS_OPEN_WRITE    0x02u
#define VFS_OPEN_CREATE   0x04u
#define VFS_OPEN_TRUNCATE 0x08u
#define VFS_OPEN_APPEND   0x10u
#define VFS_OPEN_EXCLUSIVE 0x20u
#define VFS_OPEN_CLOEXEC  0x40u
#define VFS_OPEN_NONBLOCK 0x80u
#define VFS_PATH_MAX      128
#define VFS_FILE_MAX_SIZE (4u * 1024u * 1024u)

#define VFS_STAT_FILE      1u
#define VFS_STAT_DIRECTORY 2u
#define VFS_STAT_DEVICE    3u

struct vfs_stat {
    uint64_t size;
    uint64_t inode;
    uint32_t type;
    uint32_t mode;
};

struct vfs_node_ops {
    long (*read)(void *context, size_t offset, void *buffer, size_t count);
    long (*write)(void *context, size_t offset, const void *buffer,
                  size_t count);
};

int vfs_init(void);
int vfs_mkdir(const char *path);
int vfs_create(const char *path);
int vfs_register_device(const char *path, const struct vfs_node_ops *ops,
                        void *context);
int vfs_open(const char *path, unsigned int flags);
int vfs_open_path(const char *path, unsigned int flags);
long vfs_read(int fd, void *buffer, size_t count);
long vfs_write(int fd, const void *buffer, size_t count);
int vfs_seek(int fd, size_t offset);
int vfs_get_offset(int fd, size_t *offset);
int vfs_get_size(int fd, size_t *size);
int vfs_dup(int fd);
int vfs_dup_min(int fd, int minimum_fd);
int vfs_dup2(int old_fd, int new_fd);
int vfs_get_descriptor_flags(int fd, unsigned int *flags);
int vfs_set_descriptor_flags(int fd, unsigned int flags);
int vfs_get_status_flags(int fd, unsigned int *flags);
int vfs_set_status_flags(int fd, unsigned int flags);
int vfs_stat_fd(int fd, struct vfs_stat *stat);
int vfs_stat_path(const char *path, struct vfs_stat *stat);
int vfs_chmod(const char *path, uint32_t mode);
int vfs_chdir(const char *path);
int vfs_getcwd(char *buffer, size_t size);
int vfs_close(int fd);

#endif
