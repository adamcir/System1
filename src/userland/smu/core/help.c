#include "../common/smu.h"
#include "../common/uutil.h"

int main(int argc, char** argv, char** envp) {
    (void)argc; (void)argv; (void)envp;

    u_puts(SMU_NAME " (SMU)\n");
    u_puts("MultiShell (MSh) and independent System/1 utilities\n");
    u_puts("Builtins: cd exit logout\n");
    u_puts("Programs: help clear echo ls cat pwd mkdir touch write rm ln readlink stat history sleep true false adatext kconfig sync reboot shutdown ps top kill killall renice spawn syslogon whoami id users useradd passwd hostname usermod admdo groupadd groups gpasswd chmod chown chgrp bomb swapon swapoff swapmove swapstat\n");
    u_puts("Diagnostics: bomb help, bomb all (disposable test image)\n");
    u_puts("Swap: swapon DEVICE, swapoff DEVICE, swapmove SOURCE DESTINATION, swapstat\n");
    u_puts("Tasks: spawn program [args], ps, top [-n count], kill pid, killall name, renice priority pid\n");
    u_puts("Accounts: whoami, id, users, useradd name, passwd [user], usermod -l new old, hostname [name], logout\n");
    u_puts("Admin: admdo command [args] (admdoers and root password)\n");
    u_puts("Groups: groupadd name, groups [user], usermod -aG group user, gpasswd -d user group\n");
    u_puts("Permissions: chmod 750 path, chown user:group path, chgrp group path\n");
    u_puts("Scripts: msh file.msh, msh -c command, ./file.msh\n");
    u_puts("Editing: Up/Down history, Left/Right, Insert, Delete, Tab completion\n");
    u_puts("Directories: TAB adds '/', ls -la, rm -rf dir/\n");
    u_puts("Devices: /dev/tty, /dev/console, /dev/ttyS0, /dev/kmsg\n");
    u_puts("Syntax: * ?  '...'  \"...\"  \\  #comment  ;  &&  ||\n");
    u_puts("Examples: write file.txt text | write -a file.txt more | stat file.txt | sleep 1\n");
    u_puts("Each SMU command is a separate .prg executable; SMU is not a multicall binary.\n");
    return 0;
}
