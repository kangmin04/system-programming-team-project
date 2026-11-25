/*
 * ui.c — 안내 문구 출력                                             담당: 김강민 (A)
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "errtrans.h"
#include "ui.h"

void ui_msg(enum ui_tone tone, const char *fmt, ...)
{
    int color = isatty(STDERR_FILENO);
    va_list ap;

    if (color)
        fputs(tone == UI_DIM ? "\033[2m" : "\033[33m", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (color)
        fputs("\033[0m", stderr);
    fputc('\n', stderr);
}

int ui_explain(const char *errtext, int status)
{
    static const char arrow[] = "→ "; /* err_explain은 "→ 설명" 모양으로 준다 */
    char out[512];
    const char *desc = out;

    if (!err_explain(errtext, status, out, sizeof out))
        return 0;
    if (strncmp(out, arrow, sizeof arrow - 1) == 0)
        desc += sizeof arrow - 1;
    ui_msg(UI_TIP, "💡 쉽게 말하면: %s", desc);
    return 1;
}
