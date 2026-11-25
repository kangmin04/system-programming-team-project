#include "shell.h"
#include "lineedit.h"
#include <stdio.h>
int main(void)
{
    char b[MAX_LINE];
    int n;
    while ((n = read_line("safesh> ", b, sizeof b)) >= -2) {
        if (n == -1)
            break;
        if (n == -2) {
            puts("입력 취소");
            continue;
        }
        printf("입력: [%s] (%d bytes)\n", b, n);
    }
    return 0;
}
