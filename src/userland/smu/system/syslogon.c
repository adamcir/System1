#include "system1/user.h"
#include "system1/ioctl.h"
#include "system1/fcntl.h"
#include "authutil.h"

/* kernel.cfg selects the post-login shell, never the boot supervisor. */
static void shell_path(char* out, unsigned cap) {
    char cfg[256];
    int fd = open("/etc/kernel.cfg", O_RDONLY), n;
    unsigned i = 0u;
    (void)u_copy(out, cap, "/bin/msh.prg");
    if (fd < 0) return;
    n = read(fd, cfg, sizeof(cfg)-1u);
    (void)close(fd);
    if (n <= 0) return;
    cfg[n] = 0;
    while (i < (unsigned)n) {
        unsigned a = i, b;
        while (i < (unsigned)n && cfg[i] != '\n' && cfg[i] != '\r') ++i;
        b = i;
        while (i < (unsigned)n && (cfg[i] == '\n' || cfg[i] == '\r')) cfg[i++] = 0;
        if (b-a > 6u && cfg[a]=='s' && cfg[a+1]=='h' &&
            cfg[a+2]=='e' && cfg[a+3]=='l' && cfg[a+4]=='l' &&
            cfg[a+5]=='=' && cfg[a+6]=='/' && b-a-6u < cap) {
            (void)u_copy(out, cap, cfg+a+6u);
            return;
        }
    }
}

int main(int argc, char** argv, char** envp) {
    char name[SYSTEM1_USER_NAME_CAP], path[96], password[SYSTEM1_PASSWORD_CAP];
    unsigned n = 0u, i;
    char* shell_args[] = {"msh", "--login", 0};
    char* shell_env[] = {"TTY=tty1", 0};
    (void)argc; (void)argv;
    for (i = 0; envp && envp[i]; ++i)
        if (u_streq(envp[i], "TTY=ttyS0")) shell_env[0] = "TTY=ttyS0";
    (void)ioctl(STDOUT_FILENO, TIOCSCOLOR, TTY_COLOR_WHITE);
    u_puts("\nSystem/1 Logon (");
    u_puts(shell_env[0] + 4u);
    u_puts(")\n");
    u_puts("\n");
    for (;;) {
        int key;
        n = 0u;
        (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_WHITE);
        u_puts("login: ");
        (void)ioctl(STDIN_FILENO,TIOCLINEBEGIN,0u);
        for (;;) {
            key = ioctl(STDIN_FILENO, TIOCGETKEY, 0u);
            if (key < 0 || key == 3) { u_puts("^C\n"); return 130; }
            if (key == '\n' || key == '\r') break;
            if (key == '\b' || key == 127) {
                if (n) {
                    struct system1_tty_line line;
                    name[--n]=0;
                    line.buffer=name; line.len=n; line.cursor=n;
                    (void)ioctl(STDIN_FILENO,TIOCLINEREDRAW,(unsigned)(uintptr_t)&line);
                }
            } else if (key >= 32 && key < 127 && n + 1u < sizeof(name)) {
                name[n++] = (char)key;
                (void)write(STDOUT_FILENO, name+n-1u, 1u);
            }
        }
        name[n] = 0; u_puts("\n");
        {
            int required=user_has_password(name);
            if(required<0){u_err("Credential database unavailable.\n");sleep(3);return 1;}
            auth_wipe(password,sizeof(password));
            if(required && auth_read("Password: ",password,sizeof(password))<0)return 130;
        }
        {
            int rc=user_login(name,password);
            auth_wipe(password,sizeof(password));
            if(rc==0)break;
        }
        (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_LIGHT_RED);
        u_err("Login incorrect.\n");
        (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_WHITE);
        (void)sleep(1);
    }
    shell_path(path, sizeof(path));
    /* An explicit syslogon entry is not a valid post-login shell. */
    if (u_streq(path, "/bin/syslogon.prg")) (void)u_copy(path, sizeof(path), "/bin/msh.prg");
    shell_args[0] = path;
    if (!u_streq(path, "/bin/msh.prg") && !u_streq(path, "/bin/sh.prg"))
        shell_args[1] = 0;
    if (execve(path, shell_args, shell_env) < 0)
        u_err("syslogon: unable to start configured shell\n");
    return 1; /* SInit restarts this terminal after failure. */
}
