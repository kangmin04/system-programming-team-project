/*
 * ui.c — 안내 문구 출력
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "errtrans.h"
#include "ui.h"

void ui_msg(enum ui_tone tone, const char *fmt, ...)
{
    int color = isatty(STDERR_FILENO); // valid한 터미널인지 체크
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

int ui_confirm(const char *prompt)
{
    struct termios old, raw;
    unsigned char c = 0;

    if (!isatty(STDIN_FILENO))
        return 1;
    fputs(prompt, stderr);
    if (tcgetattr(STDIN_FILENO, &old) < 0)
        return 0;
    /* 줄 단위 말고 키 하나씩, 화면에 찍지 않고, Ctrl+C도 그냥 글자로 받는다 */
    raw = old;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG);
    raw.c_iflag &= ~ICRNL;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);
    if (read(STDIN_FILENO, &c, 1) != 1)
        c = 0;
    tcsetattr(STDIN_FILENO, TCSADRAIN, &old);
    fputc('\n', stderr);
    return c == '\r' || c == '\n';
}
