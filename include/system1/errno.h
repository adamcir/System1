#ifndef SYSTEM1_USER_ERRNO_H
#define SYSTEM1_USER_ERRNO_H

#define ECHILD 10
#define EAGAIN 11
#define EPERM   1
#define ENOENT  2
#define ESRCH   3
#define EIO     5
#define E2BIG   7
#define ENOEXEC 8
#define EBADF   9
#define EACCES  13
#define EBUSY  16
#define EEXIST  17
#define ENOTDIR 20
#define EISDIR  21
#define EINVAL  22
#define ENOTTY  25
#define ENOSPC  28
#define EROFS   30
#define ENOSYS  38
#define ENOTEMPTY 39

extern int errno;

const char* strerror(int errnum);
void perror(const char* prefix);

#endif
