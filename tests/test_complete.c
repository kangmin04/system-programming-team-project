#include "lineedit.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void)
{
    char c[128][256];
    int n = complete_candidates("pw", 1, c, 128);
    int found = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(c[i], "pwd"))
            found = 1;
    assert(found);
    assert(!strcmp(line_hint("cd"), "폴더 이동"));
    assert(!strcmp(line_hint("sleep"), "정해진 시간 동안 기다리기"));
    puts("completion tests PASS");
    return 0;
}
