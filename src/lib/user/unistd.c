#include "system1/dirent.h"
#include "system1/errno.h"
#include "system1/fcntl.h"
#include "system1/stat.h"
#include "system1/time.h"
#include "system1/unistd.h"
#include "system1/swap.h"
#include "system1/mount.h"
#include "system1/task.h"
#include "system1/user.h"
#include "system1/permissions.h"

static int posix_result(int rc) {
    if (rc < 0) {
        errno = -rc;
        return -1;
    }
    return rc;
}

int open(const char* path, int flags) {
    return posix_result(system1_syscall(SYS_OPEN,
        (uint32_t)(uintptr_t)path, (uint32_t)flags, 0u, 0u));
}

int close(int fd) {
    return posix_result(system1_syscall(SYS_CLOSE, (uint32_t)fd, 0u, 0u, 0u));
}

int read(int fd, void* buf, unsigned count) {
    return posix_result(system1_syscall(SYS_READ,
        (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)count, 0u));
}

int write(int fd, const void* buf, unsigned count) {
    return posix_result(system1_syscall(SYS_WRITE,
        (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)count, 0u));
}

int lseek(int fd, int offset, unsigned whence) {
    return posix_result(system1_syscall(SYS_LSEEK,
        (uint32_t)fd, (uint32_t)offset, (uint32_t)whence, 0u));
}

int dup(int oldfd) {
    return posix_result(system1_syscall(SYS_DUP, (uint32_t)oldfd, 0u, 0u, 0u));
}

int dup2(int oldfd, int newfd) {
    return posix_result(system1_syscall(SYS_DUP2,
        (uint32_t)oldfd, (uint32_t)newfd, 0u, 0u));
}

int isatty(int fd) {
    int rc = system1_syscall(SYS_ISATTY, (uint32_t)fd, 0u, 0u, 0u);

    if (rc < 0) {
        errno = -rc;
        return 0;
    }
    if (rc == 0) {
        errno = ENOTTY;
        return 0;
    }
    return 1;
}

int access(const char* path, int mode) {
    return posix_result(system1_syscall(SYS_ACCESS,
        (uint32_t)(uintptr_t)path, (uint32_t)mode, 0u, 0u));
}

int getpid(void) {
    return posix_result(system1_syscall(SYS_GETPID, 0u, 0u, 0u, 0u));
}

int getppid(void) {
    return posix_result(system1_syscall(SYS_GETPPID, 0u, 0u, 0u, 0u));
}

int chdir(const char* path) {
    return posix_result(system1_syscall(SYS_CHDIR,
        (uint32_t)(uintptr_t)path, 0u, 0u, 0u));
}

int mkdir(const char* path) {
    return posix_result(system1_syscall(SYS_MKDIR,
        (uint32_t)(uintptr_t)path, 0u, 0u, 0u));
}

int unlink(const char* path) {
    return posix_result(system1_syscall(SYS_UNLINK,
        (uint32_t)(uintptr_t)path, 0u, 0u, 0u));
}

int rmdir(const char* path) {
    return posix_result(system1_syscall(SYS_RMDIR,
        (uint32_t)(uintptr_t)path, 0u, 0u, 0u));
}

int symlink(const char* target, const char* linkpath) {
    return posix_result(system1_syscall(SYS_SYMLINK,
        (uint32_t)(uintptr_t)target,
        (uint32_t)(uintptr_t)linkpath, 0u, 0u));
}

int readlink(const char* path, char* buf, unsigned size) {
    return posix_result(system1_syscall(SYS_READLINK,
        (uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)buf,
        (uint32_t)size, 0u));
}

int getdents(const char* path, struct dirent* entries, unsigned cap) {
    return posix_result(system1_syscall(SYS_GETDENTS,
        (uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)entries,
        (uint32_t)cap, 0u));
}

int execve(const char* path, char* const argv[], char* const envp[]) {
    return posix_result(system1_syscall(SYS_EXECVE,
        (uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)argv,
        (uint32_t)(uintptr_t)envp, 0u));
}

int stat(const char* path, struct stat* out_stat) {
    return posix_result(system1_syscall(SYS_STAT,
        (uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)out_stat, 0u, 0u));
}

int fstat(int fd, struct stat* out_stat) {
    return posix_result(system1_syscall(SYS_FSTAT,
        (uint32_t)fd, (uint32_t)(uintptr_t)out_stat, 0u, 0u));
}

char* getcwd(char* buf, unsigned size) {
    int rc = system1_syscall(SYS_GETCWD,
        (uint32_t)(uintptr_t)buf, (uint32_t)size, 0u, 0u);

    if (rc < 0) {
        errno = -rc;
        return 0;
    }
    return buf;
}

int nanosleep(const struct timespec* req, struct timespec* rem) {
    return posix_result(system1_syscall(SYS_NANOSLEEP,
        (uint32_t)(uintptr_t)req,
        (uint32_t)(uintptr_t)rem, 0u, 0u));
}

unsigned sleep(unsigned seconds) {
    struct timespec req;
    req.tv_sec = (int32_t)seconds;
    req.tv_nsec = 0;
    return (nanosleep(&req, 0) == 0) ? 0u : seconds;
}

int usleep(unsigned usec) {
    struct timespec req;

    req.tv_sec = (int32_t)(usec / 1000000u);
    req.tv_nsec = (int32_t)((usec % 1000000u) * 1000u);
    return nanosleep(&req, 0);
}

void sync(void) {
    (void)system1_syscall(SYS_SYNC, 0u, 0u, 0u, 0u);
}

void _exit(int status) {
    (void)system1_syscall(SYS_EXIT, (uint32_t)status, 0u, 0u, 0u);
    for (;;) {
    }
}

int ioctl(int fd, unsigned request, unsigned arg) {
    return posix_result(system1_syscall(SYS_IOCTL,
        (uint32_t)fd, (uint32_t)request, (uint32_t)arg, 0u));
}

int reboot(unsigned how) {
    return posix_result(system1_syscall(SYS_REBOOT,
        (uint32_t)how, 0u, 0u, 0u));
}

int task_list(system1_task_info_t* out, unsigned cap) {
    return posix_result(system1_syscall(SYS_TASK_LIST, (uint32_t)(uintptr_t)out, cap, 0u, 0u));
}
int task_kill(unsigned pid) {
    return posix_result(system1_syscall(SYS_TASK_KILL, pid, 0u, 0u, 0u));
}
int task_set_priority(unsigned pid, unsigned priority) {
    return posix_result(system1_syscall(SYS_TASK_PRIORITY, pid, priority, 0u, 0u));
}
int task_spawn(const char* path, char* const argv[], char* const envp[]) {
    return posix_result(system1_syscall(SYS_TASK_SPAWN, (uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)argv, (uint32_t)(uintptr_t)envp, 0u));
}
unsigned task_ticks(void) {
    return (unsigned)system1_syscall(SYS_TASK_TICKS, 0u, 0u, 0u, 0u);
}
int task_yield(void) {
    return posix_result(system1_syscall(SYS_TASK_YIELD, 0u, 0u, 0u, 0u));
}

int user_info(system1_user_t* out) {
    return posix_result(system1_syscall(SYS_USER_INFO, (uint32_t)(uintptr_t)out, 0u, 0u, 0u));
}
int user_list(system1_user_t* out, unsigned cap) {
    return posix_result(system1_syscall(SYS_USER_LIST, (uint32_t)(uintptr_t)out, cap, 0u, 0u));
}
int user_login(const char* name, const char* password) {
    return posix_result(system1_syscall(SYS_USER_LOGIN, (uint32_t)(uintptr_t)name, (uint32_t)(uintptr_t)password, 0u, 0u));
}
int user_add(const char* name) {
    return posix_result(system1_syscall(SYS_USER_ADD, (uint32_t)(uintptr_t)name, 0u, 0u, 0u));
}

int user_passwd(const char* name,const char* old,const char* password) {
    return posix_result(system1_syscall(SYS_USER_PASSWD,(uint32_t)(uintptr_t)name,(uint32_t)(uintptr_t)old,(uint32_t)(uintptr_t)password,0));
}
int user_rename(const char* old,const char* name) {
    return posix_result(system1_syscall(SYS_USER_RENAME,(uint32_t)(uintptr_t)old,(uint32_t)(uintptr_t)name,0,0));
}
int user_has_password(const char* name) { return posix_result(system1_syscall(SYS_USER_HAS_PASSWORD,(uint32_t)(uintptr_t)name,0,0,0)); }
int system_hostname(char* out,unsigned cap) { return posix_result(system1_syscall(SYS_HOSTNAME_GET,(uint32_t)(uintptr_t)out,cap,0,0)); }
int system_set_hostname(const char* name) { return posix_result(system1_syscall(SYS_HOSTNAME_SET,(uint32_t)(uintptr_t)name,0,0,0)); }

int admdo_exec(const char* path, char* const argv[], char* root_password) {
    return posix_result(system1_syscall(SYS_ADMDO_EXEC,
        (uint32_t)(uintptr_t)path,(uint32_t)(uintptr_t)argv,
        (uint32_t)(uintptr_t)root_password,0u));
}

int group_list(system1_group_t*out,unsigned cap){return posix_result(system1_syscall(SYS_GROUP_LIST,(uint32_t)(uintptr_t)out,cap,0,0));}
int group_info(const char*user,system1_membership_t*out){return posix_result(system1_syscall(SYS_GROUP_INFO,(uint32_t)(uintptr_t)user,(uint32_t)(uintptr_t)out,0,0));}
int group_add(const char*name){return posix_result(system1_syscall(SYS_GROUP_ADD,(uint32_t)(uintptr_t)name,0,0,0));}
int group_change(const char*user,const char*group,unsigned op){return posix_result(system1_syscall(SYS_GROUP_CHANGE,(uint32_t)(uintptr_t)user,(uint32_t)(uintptr_t)group,op,0));}
int file_perm(const char*path,system1_file_perm_t*out){return posix_result(system1_syscall(SYS_FILE_PERM,(uint32_t)(uintptr_t)path,(uint32_t)(uintptr_t)out,0,0));}
int file_lperm(const char*path,system1_file_perm_t*out){return posix_result(system1_syscall(SYS_FILE_PERM,(uint32_t)(uintptr_t)path,(uint32_t)(uintptr_t)out,1u,0));}
int file_chmod(const char*path,unsigned mode){return posix_result(system1_syscall(SYS_FILE_CHMOD,(uint32_t)(uintptr_t)path,mode,0,0));}
int file_chown(const char*path,unsigned uid,unsigned gid){return posix_result(system1_syscall(SYS_FILE_CHOWN,(uint32_t)(uintptr_t)path,uid,gid,0));}
int admdo_allowed(void){return posix_result(system1_syscall(SYS_ADMDO_ALLOWED,0,0,0,0));}

int fork(void) { return posix_result(system1_syscall(SYS_FORK,0,0,0,0)); }
int waitpid(int pid,int* status,unsigned options) {
    return posix_result(system1_syscall(SYS_WAITPID,(uint32_t)pid,(uint32_t)(uintptr_t)status,options,0));
}
int wait(int* status) { return waitpid(-1,status,0); }
int system1_run(const char* path,char* const argv[],char* const envp[]) {
    return posix_result(system1_syscall(SYS_RUN_WAIT,(uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)argv,(uint32_t)(uintptr_t)envp,0));
}
int init_session(const char* path,char* const argv[],char* const envp[],const char* tty) {
    return posix_result(system1_syscall(SYS_INIT_SESSION,(uint32_t)(uintptr_t)path,
        (uint32_t)(uintptr_t)argv,(uint32_t)(uintptr_t)envp,(uint32_t)(uintptr_t)tty));
}

int swapon(const char* device) {
    return posix_result(system1_syscall(SYS_SWAP_CONTROL,SYSTEM1_SWAP_ON,(uint32_t)(uintptr_t)device,0,0));
}
int swapoff(const char* device) {
    return posix_result(system1_syscall(SYS_SWAP_CONTROL,SYSTEM1_SWAP_OFF,(uint32_t)(uintptr_t)device,0,0));
}
int swapmove(const char* source,const char* destination) {
    return posix_result(system1_syscall(SYS_SWAP_CONTROL,SYSTEM1_SWAP_MOVE,
        (uint32_t)(uintptr_t)source,(uint32_t)(uintptr_t)destination,0));
}
int swaplist(system1_swap_info_t* out,unsigned cap) {
    return posix_result(system1_syscall(SYS_SWAP_LIST,(uint32_t)(uintptr_t)out,cap,0,0));
}

int mount(const char* device, const char* path) {
    return posix_result(system1_syscall(SYS_MOUNT, (uint32_t)(uintptr_t)device,
        (uint32_t)(uintptr_t)path, 0u, 0u));
}

int mount_rw(const char* device, const char* path) {
    return posix_result(system1_syscall(SYS_MOUNT, (uint32_t)(uintptr_t)device,
        (uint32_t)(uintptr_t)path, 1u, 0u));
}

int umount(const char* path) {
    return posix_result(system1_syscall(SYS_UMOUNT, (uint32_t)(uintptr_t)path, 0u, 0u, 0u));
}
