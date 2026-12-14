#include "system1/swap.h"
#include "system1/errno.h"
#include "taskutil.h"
int main(void) {
    system1_swap_info_t a[SYSTEM1_SWAP_CAP];
    int n = swaplist(a, SYSTEM1_SWAP_CAP);
    if (n < 0) { perror("swapstat"); return 1; }
    u_puts("Device          Size(KiB)  Used(KiB)\n");
    for (int i=0;i<n;++i) {
        task_col_text(a[i].name,15);
        task_col_num(a[i].total_pages*4u,10);
        task_col_num(a[i].used_pages*4u,10);
        u_puts("\n");
    }
    if (!n) u_puts("No active swap.\n");
    return 0;
}
