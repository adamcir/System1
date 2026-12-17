#include "system1/unistd.h"
#include "../common/uutil.h"

static void echo_arg(const char* s, int escapes) {
    if (!escapes) { u_puts(s); return; }
    while (*s) {
        char c = *s++;
        if (c == '\\' && *s) {
            switch (*s) {
                case 'a': c = '\a'; break;
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case 'b': c = '\b'; break;
                case 'e': c = 27; break;
                case '\\': c = '\\'; break;
                default: (void)write(1, &c, 1); continue;
            }
            ++s;
        }
        (void)write(1, &c, 1);
    }
}

int main(int argc, char** argv, char** envp) {
    int i = 1, escapes = 0, newline = 1, first;
    (void)envp;
    while (i < argc) {
        if (u_streq(argv[i], "-e")) escapes = 1;
        else if (u_streq(argv[i], "-E")) escapes = 0;
        else if (u_streq(argv[i], "-n")) newline = 0;
        else break;
        ++i;
    }
    first = i;
    for (; i < argc; ++i) {
        if (i > first) u_puts(" ");
        echo_arg(argv[i], escapes);
    }
    if (newline) u_puts("\n");
    return 0;
}
