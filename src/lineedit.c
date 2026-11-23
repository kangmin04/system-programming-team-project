#define _XOPEN_SOURCE 700
#include "shell.h"
#include "lineedit.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>
#include <stdlib.h>

static char history[50][MAX_LINE];
static int hcount;
static size_t previous(const char *b, size_t p)
{
    if (!p)
        return 0;
    do {
        --p;
    } while (p && ((unsigned char)b[p] & 0xc0) == 0x80);
    return p;
}
static size_t following(const char *b, size_t p, size_t n)
{
    if (p >= n)
        return n;
    p++;
    while (p < n && ((unsigned char)b[p] & 0xc0) == 0x80)
        p++;
    return p;
}
static int columns(const char *s, size_t bytes)
{
    int width = 0;
    mbstate_t st = {0};
    size_t p = 0;
    while (p < bytes) {
        wchar_t wc;
        size_t k = mbrtowc(&wc, s + p, bytes - p, &st);
        if (k == (size_t)-1 || k == (size_t)-2 || k == 0) {
            width++;
            p++;
            memset(&st, 0, sizeof st);
            continue;
        }
        int w = wcwidth(wc);
        width += w > 0 ? w : 0;
        p += k;
    }
    return width;
}
static void draw(const char *prompt, const char *buf, size_t len, size_t cur, const char *hint)
{
    printf("\r\033[J%s%.*s", prompt, (int)len, buf);
    if (hint && *hint)
        printf("\n\033[2m힌트: %s\033[0m", hint);
    printf("\r\033[%dA", hint && *hint ? 1 : 0); /* return to prompt line */
    int width = columns(prompt, strlen(prompt)) + columns(buf, cur);
    if (width)
        printf("\033[%dC", width);
    fflush(stdout);
}
static const char *current_hint(const char *buf, size_t len)
{
    static char cmd[256];
    size_t i = 0;
    while (i < len && (buf[i] == ' ' || buf[i] == '\t'))
        i++;
    size_t start = i;
    while (i < len && buf[i] != ' ' && buf[i] != '\t' && i - start < sizeof cmd - 1)
        i++;
    memcpy(cmd, buf + start, i - start);
    cmd[i - start] = 0;
    return line_hint(cmd);
}
static int insert(char *buf, size_t *len, size_t *cur, size_t cap, const char *s, size_t count)
{
    if (*len + count >= cap)
        return 0;
    memmove(buf + *cur + count, buf + *cur, *len - *cur + 1);
    memcpy(buf + *cur, s, count);
    *len += count;
    *cur += count;
    return 1;
}
static int utfbytes(unsigned char c)
{
    return c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
}
int read_line(const char *prompt, char *out, size_t cap)
{
    if (!prompt)
        prompt = "safesh> ";
    if (!out || cap < 2)
        return -1;
    setlocale(LC_CTYPE, "");
    struct termios old, t;
    if (tcgetattr(STDIN_FILENO, &old) < 0)
        return -1;
    t = old;
    t.c_lflag &= ~(ICANON | ECHO | ISIG);
    t.c_iflag &= ~(IXON | ICRNL);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSADRAIN, &t) < 0)
        return -1;
    size_t len = 0, cur = 0;
    out[0] = 0;
    int histidx = hcount, result = -1;
    char scratch[MAX_LINE] = "";
    draw(prompt, out, len, cur, NULL);
    for (;;) {
        unsigned char c;
        ssize_t nr = read(STDIN_FILENO, &c, 1);
        if (nr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (!nr)
            break;
        if (c == '\r' || c == '\n') {
            result = (int)len;
            break;
        }
        if (c == 3) {
            len = cur = 0;
            out[0] = 0;
            result = -2;
            break;
        }
        if (c == 4) {
            if (!len) {
                result = -1;
                break;
            }
            continue;
        }
        if (c == 127 || c == 8) {
            if (cur) {
                size_t st = previous(out, cur);
                memmove(out + st, out + cur, len - cur + 1);
                len -= cur - st;
                cur = st;
            }
        } else if (c == 27) {
            unsigned char a, b;
            if (read(STDIN_FILENO, &a, 1) != 1)
                continue;
            if (a == '[') {
                if (read(STDIN_FILENO, &b, 1) != 1)
                    continue;
                if (b == 'D')
                    cur = previous(out, cur);
                else if (b == 'C')
                    cur = following(out, cur, len);
                else if (b == 'A' && hcount) {
                    if (histidx == hcount)
                        snprintf(scratch, sizeof scratch, "%s", out);
                    if (histidx > 0)
                        histidx--;
                    snprintf(out, cap, "%s", history[histidx]);
                    len = cur = strlen(out);
                } else if (b == 'B' && histidx < hcount) {
                    histidx++;
                    snprintf(out, cap, "%s", histidx == hcount ? scratch : history[histidx]);
                    len = cur = strlen(out);
                } else if (b == '3') {
                    unsigned char tilde;
                    if (read(STDIN_FILENO, &tilde, 1) == 1 && tilde == '~' && cur < len) {
                        size_t end = following(out, cur, len);
                        memmove(out + cur, out + end, len - end + 1);
                        len -= end - cur;
                    }
                }
            }
        } else if (c == '\t') {
            size_t st = cur;
            while (st && out[st - 1] != ' ' && out[st - 1] != '\t' && out[st - 1] != '|' &&
                   out[st - 1] != '<' && out[st - 1] != '>')
                st--;
            char prefix[256];
            size_t pn = cur - st;
            if (pn >= sizeof prefix)
                continue;
            memcpy(prefix, out + st, pn);
            prefix[pn] = 0;
            int command = 1;
            for (size_t j = 0; j < st; j++)
                if (out[j] == ' ' || out[j] == '\t')
                    command = 0;
                else if (out[j] == '|')
                    command = 1;
            char choices[128][256];
            int n = complete_candidates(prefix, command, choices, 128);
            if (n == 1) {
                size_t add = strlen(choices[0]);
                if (add >= pn && strncmp(choices[0], prefix, pn) == 0)
                    insert(out, &len, &cur, cap, choices[0] + pn, add - pn);
            } else if (n > 1) {
                printf("\n");
                for (int i = 0; i < n; i++)
                    printf("%s%s", choices[i], i == n - 1 ? "\n" : "  ");
                /* reset redraw origin after candidate listing */
                printf("%s", prompt);
                fflush(stdout);
            }
        } else if (c >= 32) {
            char seq[4];
            seq[0] = (char)c;
            int count = utfbytes(c), ok = 1;
            for (int j = 1; j < count; j++) {
                unsigned char b;
                if (read(STDIN_FILENO, &b, 1) != 1) {
                    ok = 0;
                    break;
                }
                seq[j] = (char)b;
            }
            if (ok)
                insert(out, &len, &cur, cap, seq, (size_t)count);
        }
        draw(prompt, out, len, cur, current_hint(out, len));
    }
    tcsetattr(STDIN_FILENO, TCSADRAIN, &old);
    printf("\n");
    fflush(stdout);
    if (result >= 0 && len && (hcount == 0 || strcmp(history[hcount - 1], out) != 0)) {
        if (hcount == 50) {
            memmove(history, history + 1, 49 * sizeof history[0]);
            hcount = 49;
        }
        snprintf(history[hcount++], MAX_LINE, "%s", out);
    }
    return result;
}
