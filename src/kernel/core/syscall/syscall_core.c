#include "syscall_core.h"
#include "fs.h"
#include "posix.h"
#include "process_core.h"
#include "account_core.h"
#include "group_core.h"
#include "password_core.h"
#include "interrupts.h"
#include "usermode.h"
#include "system1/mount.h"
#include "system1/ioctl.h"

static int user_span(uintptr_t p, uintptr_t n) {
    return usermode_user_span(p, n, 0);
}

static int user_output(uintptr_t p, uintptr_t n) {
    return usermode_user_span(p, n, 1);
}

static int user_path(uintptr_t p) {
    uint32_t i;
    for (i = 0u; i < FS_PATH_CAP; ++i) {
        if (!user_span(p + i, 1u)) return 0;
        if (!((const char*)p)[i]) return 1;
    }
    return 0;
}
static int user_password(uintptr_t p) {
    uint32_t i;
    for (i=0;i<SYSTEM1_PASSWORD_CAP;++i) {
        if (!user_span(p+i,1u)) return 0;
        if (!((const char*)p)[i]) return 1;
    }
    return 0;
}
static int user_args_valid(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2) {
    switch (nr) {
        case SYS_READ:
            return user_output(a1, a2);
        case SYS_WRITE:
            return user_span(a1, a2);
        case SYS_OPEN: case SYS_CHDIR: case SYS_MKDIR: case SYS_UNLINK:
        case SYS_RMDIR: case SYS_ACCESS:
            return user_path(a0);
        case SYS_STAT:
            return user_path(a0) && user_output(a1, sizeof(fs_stat_t));
        case SYS_FSTAT:
            return user_output(a1, sizeof(fs_stat_t));
        case SYS_GETCWD:
            return user_output(a0, a1);
        case SYS_SYMLINK:
            return user_path(a0) && user_path(a1);
        case SYS_READLINK:
            return user_path(a0) && user_output(a1, a2);
        case SYS_GETDENTS:
            return user_path(a0) && user_output(a1,
                (a2 > 64u ? 64u : a2) * sizeof(system1_dirent_t));
        case SYS_NANOSLEEP:
            return user_span(a0, sizeof(posix_timespec_t)) &&
                (!a1 || user_output(a1, sizeof(posix_timespec_t)));
        case SYS_IOCTL:
            if (a1 == TIOCDRAWFRAME) return user_span(a2, sizeof(struct system1_tty_frame));
            if (a1 == TIOCLINEREDRAW) {
                struct line { const char* buffer; uint32_t len, cursor; };
                const struct line* l = (const struct line*)(uintptr_t)a2;
                if (!user_span(a2, sizeof(*l))) return 0;
                return l->cursor <= l->len && user_span((uintptr_t)l->buffer, l->len);
            }
            return 1;
        default: return 1;
    }
}

/* Copy canonical device name while the syscall's VM is pinned. */
static int swap_name(uintptr_t ptr, char out[SYSTEM1_SWAP_NAME_CAP]) {
    const char* s = (const char*)ptr;
    unsigned n = 0;
    if (!user_path(ptr)) return 0;
    if (s[0] == '/' && s[1] == 'd' && s[2] == 'e' && s[3] == 'v' && s[4] == '/') s += 5;
    if (s[0] == 'f' && s[1] == 'd' && s[2] == '0' && !s[3]) s = "floppy";
    while (*s) {
        char ch = *s++;
        if (n + 1u >= SYSTEM1_SWAP_NAME_CAP ||
            !((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_'))
            return 0;
        out[n++] = ch;
    }
    out[n] = 0;
    return n != 0;
}

void syscall_core_init(void) {
    /* process_init() is performed once by bootstrap before syscall init. */
    posix_init();
}

int syscall_core_dispatch(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {

    if (!user_args_valid(nr, a0, a1, a2)) return -POSIX_EINVAL;
    if(nr==SYS_ADMDO_ALLOWED)return group_core_admdo_allowed();
    if(nr==SYS_GROUP_LIST){
        if(!a1||a1>SYSTEM1_GROUP_CAP||!user_output(a0,a1*sizeof(system1_group_t)))return -POSIX_EINVAL;
        return group_core_list((system1_group_t*)(uintptr_t)a0,a1);
    }
    if(nr==SYS_GROUP_INFO){
        if(!user_path(a0)||!user_output(a1,sizeof(system1_membership_t)))return -POSIX_EINVAL;
        return group_core_info((const char*)(uintptr_t)a0,(system1_membership_t*)(uintptr_t)a1);
    }
    if(nr==SYS_GROUP_ADD)return user_path(a0)?group_core_add((const char*)(uintptr_t)a0):-POSIX_EINVAL;
    if(nr==SYS_GROUP_CHANGE){
        if(!user_path(a0)||!user_path(a1))return -POSIX_EINVAL;
        return group_core_change((const char*)(uintptr_t)a0,(const char*)(uintptr_t)a1,a2);
    }
    if(nr==SYS_FILE_PERM||nr==SYS_FILE_CHMOD||nr==SYS_FILE_CHOWN){
        int rc;
        if(process_core_current()->uid==SYSTEM1_UID_NONE)return -POSIX_EPERM;
        if(!user_path(a0))return -POSIX_EINVAL;
        if(nr==SYS_FILE_PERM){
            if(!user_output(a1,sizeof(system1_file_perm_t)))return -POSIX_EINVAL;
            if(a2>1u)return -POSIX_EINVAL;
            rc=a2?fs_core_get_lperm((const char*)(uintptr_t)a0,(system1_file_perm_t*)(uintptr_t)a1):
                  fs_core_get_perm((const char*)(uintptr_t)a0,(system1_file_perm_t*)(uintptr_t)a1);
        }else if(nr==SYS_FILE_CHMOD)rc=fs_core_chmod((const char*)(uintptr_t)a0,a1);
        else rc=fs_core_chown((const char*)(uintptr_t)a0,a1,a2);
        return rc==FS_OK?0:-fs_core_to_errno(rc);
    }
    if (nr == SYS_ADMDO_EXEC) {
        char* secret=(char*)(uintptr_t)a2;
        uint32_t n=0u;
        int rc;
        if(!user_path(a0)||!user_password(a2))return -POSIX_EINVAL;
        while(secret[n])++n;
        if (!user_output(a2, n)) return -POSIX_EINVAL;
        if(process_core_current()->uid!=0u && posix_isatty(0)<=0)
            rc=-POSIX_ENOTTY;
        else rc=account_core_admin_auth(secret);
        password_wipe(secret,n);
        if(rc<0)return rc;
        return usermode_admin_exec((const char*)(uintptr_t)a0,
                                   (char* const*)(uintptr_t)a1);
    }
    if (nr == SYS_USER_INFO) {
        if (!user_output(a0, sizeof(system1_user_t))) return -POSIX_EINVAL;
        return account_core_info((system1_user_t*)(uintptr_t)a0);
    }
    if (nr == SYS_USER_LIST) {
        if (!a1 || a1 > SYSTEM1_USER_CAP || !user_output(a0, a1 * sizeof(system1_user_t)))
            return -POSIX_EINVAL;
        return account_core_list((system1_user_t*)(uintptr_t)a0, a1);
    }
    if (nr == SYS_USER_HAS_PASSWORD)
        return user_path(a0) ? account_core_has_password((const char*)(uintptr_t)a0) : -POSIX_EINVAL;
    if (nr == SYS_USER_LOGIN) {
        if (!user_path(a0) || !user_password(a1)) return -POSIX_EINVAL;
        return account_core_login((const char*)(uintptr_t)a0,(const char*)(uintptr_t)a1);
    }
    if (nr == SYS_USER_ADD || nr == SYS_HOSTNAME_SET) {
        if (!user_path(a0)) return -POSIX_EINVAL;
        return nr == SYS_USER_ADD ? account_core_add((const char*)(uintptr_t)a0) :
               account_core_set_hostname((const char*)(uintptr_t)a0);
    }
    if (nr == SYS_USER_PASSWD) {
        if (!user_path(a0)||!user_password(a1)||!user_password(a2)) return -POSIX_EINVAL;
        return account_core_passwd((const char*)(uintptr_t)a0,(const char*)(uintptr_t)a1,(const char*)(uintptr_t)a2);
    }
    if (nr == SYS_USER_RENAME) {
        if (!user_path(a0)||!user_path(a1)) return -POSIX_EINVAL;
        return account_core_rename((const char*)(uintptr_t)a0,(const char*)(uintptr_t)a1);
    }
    if (nr == SYS_HOSTNAME_GET) {
        if (!a1||a1>128u||!user_output(a0,a1)) return -POSIX_EINVAL;
        return account_core_hostname((char*)(uintptr_t)a0,a1);
    }
    if (process_core_current()->uid == SYSTEM1_UID_NONE &&
        nr != SYS_READ && nr != SYS_WRITE && nr != SYS_IOCTL && nr != SYS_ISATTY &&
        nr != SYS_NANOSLEEP && nr != SYS_EXIT && nr != SYS_GETPID &&
        nr != SYS_GETPPID && nr != SYS_TASK_YIELD)
        return -POSIX_EPERM;
    if (nr == SYS_MOUNT || nr == SYS_UMOUNT) {
        int rc;
        if (process_core_current()->uid != 0u) return -POSIX_EPERM;
        if (!user_path(a0) || (nr == SYS_MOUNT && (!user_path(a1) || a2 > 1u))) return -POSIX_EINVAL;
        rc = nr == SYS_MOUNT ? fs_core_mount((const char*)(uintptr_t)a0, (const char*)(uintptr_t)a1, (int)a2) :
                               fs_core_umount((const char*)(uintptr_t)a0);
        return -fs_core_to_errno(rc);
    }
    if (nr == SYS_SWAP_CONTROL) {
        char source[SYSTEM1_SWAP_NAME_CAP], target[SYSTEM1_SWAP_NAME_CAP];
        if (process_core_current()->uid != 0u) return -POSIX_EPERM;
        if (!swap_name(a1, source)) return -POSIX_EINVAL;
        if (a0 == SYSTEM1_SWAP_MOVE && !swap_name(a2, target)) return -POSIX_EINVAL;
        return usermode_swap_control(a0, source, a0 == SYSTEM1_SWAP_MOVE ? target : 0);
    }
    if (nr == SYS_SWAP_LIST) {
        if (!a1 || a1 > SYSTEM1_SWAP_CAP ||
            !user_output(a0, a1 * sizeof(system1_swap_info_t))) return -POSIX_EINVAL;
        return usermode_swap_snapshot((system1_swap_info_t*)(uintptr_t)a0, a1);
    }
    if (nr == SYS_REBOOT && process_core_current()->uid != 0u) return -POSIX_EPERM;
    if (nr == SYS_TASK_LIST) {
        if (!a1 || a1 > SYSTEM1_TASK_CAP) return -POSIX_EINVAL;
        if (a1 > PROCESS_MAX) a1 = PROCESS_MAX;
        if (!user_output(a0, a1 * sizeof(system1_task_info_t)))
            return -POSIX_EINVAL;
        return process_core_snapshot((system1_task_info_t*)(uintptr_t)a0, a1);
    }
    if (nr == SYS_TASK_TICKS) return (int)(uint32_t)timer_ticks_get();
    if (nr == SYS_TASK_KILL) return usermode_kill(a0);
    if (nr == SYS_TASK_PRIORITY) return usermode_set_priority(a0, a1);
    if (nr == SYS_TASK_SPAWN)
        return usermode_spawn((const char*)(uintptr_t)a0,
                              (char* const*)(uintptr_t)a1, (char* const*)(uintptr_t)a2, 0);
    if (nr == SYS_TASK_YIELD) { usermode_pause(); return 0; }

    if (nr == SYS_READ) {
        return posix_read((int)a0, (void*)(uintptr_t)a1, a2);
    }

    if (nr == SYS_WRITE) {
        return posix_write((int)a0, (const void*)(uintptr_t)a1, a2);
    }

    if (nr == SYS_OPEN) {
        return posix_open((const char*)(uintptr_t)a0, a1);
    }

    if (nr == SYS_CLOSE) {
        return posix_close((int)a0);
    }

    if (nr == SYS_FSTAT) {
        return posix_fstat((int)a0, (fs_stat_t*)(uintptr_t)a1);
    }

    if (nr == SYS_LSEEK) {
        return posix_lseek((int)a0, (int)a1, a2);
    }

    if (nr == SYS_STAT) {
        return posix_stat((const char*)(uintptr_t)a0, (fs_stat_t*)(uintptr_t)a1);
    }

    if (nr == SYS_GETCWD) {
        const char* cwd = fs_get_cwd_path();
        char* out = (char*)(uintptr_t)a0;
        uint32_t cap = a1;
        uint32_t i;

        if (out == 0 || cap == 0u) {
            return -POSIX_EINVAL;
        }

        for (i = 0u; i + 1u < cap && cwd[i] != '\0'; ++i) {
            out[i] = cwd[i];
        }

        out[i] = '\0';
        return (int)i;
    }

    if (nr == SYS_CHDIR) {
        int rc = fs_change_dir((const char*)(uintptr_t)a0);
        if (rc != FS_OK) {
            return -fs_to_errno(rc);
        }
        return 0;
    }

    if (nr == SYS_MKDIR) {
        int rc = fs_make_dir((const char*)(uintptr_t)a0);
        if (rc != FS_OK) {
            return -fs_to_errno(rc);
        }
        return 0;
    }

    if (nr == SYS_UNLINK) {
        return posix_unlink((const char*)(uintptr_t)a0);
    }

    if (nr == SYS_RMDIR) {
        return posix_rmdir((const char*)(uintptr_t)a0);
    }
    if (nr == SYS_IOCTL) {
        return posix_ioctl((int)a0, a1, a2);
    }

    if (nr == SYS_ACCESS) {
        return posix_access((const char*)(uintptr_t)a0, a1);
    }

    if (nr == SYS_DUP) {
        return posix_dup((int)a0);
    }

    if (nr == SYS_DUP2) {
        return posix_dup2((int)a0, (int)a1);
    }

    if (nr == SYS_NANOSLEEP) {
        return posix_nanosleep((const posix_timespec_t*)(uintptr_t)a0,
                               (posix_timespec_t*)(uintptr_t)a1);
    }

    if (nr == SYS_SYNC) {
        return posix_sync();
    }

    if (nr == SYS_GETPID) {
        return posix_getpid();
    }

    if (nr == SYS_REBOOT) {
        return posix_reboot(a0);
    }

    if (nr == SYS_ISATTY) {
        return posix_isatty((int)a0);
    }

    if (nr == SYS_GETPPID) {
        return posix_getppid();
    }

    if (nr == SYS_SYMLINK) {
        return posix_symlink((const char*)(uintptr_t)a0,
                             (const char*)(uintptr_t)a1);
    }

    if (nr == SYS_READLINK) {
        return posix_readlink((const char*)(uintptr_t)a0,
                              (char*)(uintptr_t)a1, a2);
    }

    if (nr == SYS_GETDENTS) {
        return posix_getdents((const char*)(uintptr_t)a0,
                              (system1_dirent_t*)(uintptr_t)a1, a2);
    }

    if (nr == SYS_FORK) return usermode_fork();
    if (nr == SYS_WAITPID) {
        if (a1 && !user_output(a1, sizeof(int))) return -POSIX_EINVAL;
        return usermode_waitpid((int)a0, (int*)(uintptr_t)a1, a2);
    }
    if (nr == SYS_INIT_SESSION) {
        if (!user_path(a3)) return -POSIX_EINVAL;
        return usermode_spawn_session((const char*)(uintptr_t)a0,
            (char* const*)(uintptr_t)a1, (char* const*)(uintptr_t)a2,
            (const char*)(uintptr_t)a3);
    }
    if (nr == SYS_RUN_WAIT) {
        return posix_execve((const char*)(uintptr_t)a0, (char* const*)(uintptr_t)a1, (char* const*)(uintptr_t)a2);
    }
    if (nr == SYS_EXECVE) {
        return usermode_replace((const char*)(uintptr_t)a0, (char* const*)(uintptr_t)a1, (char* const*)(uintptr_t)a2);
    }

    if (nr == SYS_EXIT) {
        posix_exit((int)a0);
        return 0;
    }

    return -POSIX_EINVAL;
}
