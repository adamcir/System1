#ifndef SYSTEM1_MOUNT_H
#define SYSTEM1_MOUNT_H

#define SYS_MOUNT 232u
#define SYS_UMOUNT 233u

int mount(const char* device, const char* path);
int mount_rw(const char* device, const char* path);
int umount(const char* path);

#endif
