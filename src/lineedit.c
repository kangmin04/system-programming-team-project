#define _XOPEN_SOURCE 700
#include "shell.h"
#include "lineedit.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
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
/* s 앞에서부터 화면 max칸 안에 들어가는 바이트 수. 한글 같은 여러 바이트 글자 중간에서 자르지 않는다 */
static size_t fit_bytes(const char *s, int max)
{
    size_t n = strlen(s), p = 0;
    mbstate_t st = {0};
    int width = 0;
    while (p < n) {
        wchar_t wc;
        size_t k = mbrtowc(&wc, s + p, n - p, &st);
        int w;
        if (k == (size_t)-1 || k == (size_t)-2 || k == 0) {
            k = 1;
            w = 1;
            memset(&st, 0, sizeof st);
        } else {
            w = wcwidth(wc);
            if (w < 0)
                w = 0;
        }
        if (width + w > max)
            break;
        width += w;
        p += k;
    }
    return p;
}
static int term_columns(void)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        return ws.ws_col;
    return 80;
}

/*
    draw: 
    \r             줄 맨 앞으로
    \033[J         거기서부터 아래를 전부 지우기 (옛 내용, 옛 힌트 줄)
    safesh> rm     프롬프트와 버퍼 찍기
    \n\033[2m힌트: 파일 삭제 (되돌리기 확인)\033[0m   다음 줄에 흐린 글씨로 힌트
    \r\033[1A      줄 맨 앞으로 가서 한 줄 위로
    \033[10C       오른쪽으로 10칸 ("safesh> " 8칸 + "rm" 2칸)
*/
static void draw(const char *prompt, const char *buf, size_t len, size_t cur, const char *hint)
{
    // \033[J : 커서부터 화면 끝까지 지우기
    printf("\r\033[J%s%.*s", prompt, (int)len, buf);
    if (hint && *hint) {
        /* 힌트가 터미널 폭을 넘으면 두 줄로 꺾여서 아래 \033[1A(한 줄 위로)로는 입력 줄에 못 돌아온다.
         * 그래서 한 줄에 들어가게 자른다. 2칸은 여유분: ⚠️, … 를 1칸으로 세는 wcwidth와
         * 2칸으로 그리는 터미널의 차이를 메운다. */
        const char *label = "힌트: ";
        int room = term_columns() - columns(label, strlen(label)) - 2;
        size_t keep = fit_bytes(hint, room > 0 ? room : 0);
        printf("\n\033[2m%s%.*s%s\033[0m", label, (int)keep, hint, hint[keep] ? "…" : "");
    }
    printf("\r");
    if (hint && *hint)
        printf("\033[1A"); /* 힌트 줄을 그렸을 때만 한 줄 위로 */
    int width = columns(prompt, strlen(prompt)) + columns(buf, cur);
    if (width)
        printf("\033[%dC", width);
    fflush(stdout);
}
static const char *current_hint(const char *buf, size_t len)
{
    static char line[MAX_LINE];
    if (len >= sizeof line)
        len = sizeof line - 1;
    memcpy(line, buf, len);
    line[len] = 0;
    return line_hint_full(line);
}
static int insert(char *buf, size_t *len, size_t *cur, size_t cap, const char *s, size_t count)
{
    if (*len + count >= cap) // 자리 꽉 찼는지 확인
        return 0;
    memmove(buf + *cur + count, buf + *cur, *len - *cur + 1); // 한칸밀기
    memcpy(buf + *cur, s, count);                             // 빈자리에 새 글자 쓰기
    *len += count;
    *cur += count;
    return 1;
}
static int utfbytes(unsigned char c)
{
    return c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
}

enum { K_NONE, K_LEFT, K_RIGHT, K_UP, K_DOWN, K_DELETE, K_TIMELINE };

/* ESC 뒤에 오는 바이트를 시퀀스 끝까지 읽어서 키 하나로 바꾼다.
 * 모르는 키도 끝까지 읽어 버려야 "8~" 같은 찌꺼기가 입력 줄에 글자로 들어가지 않는다.
 *   ESC [ <숫자;숫자> <끝글자>  (CSI)  방향키 ESC[A, Delete ESC[3~, F2 ESC[12~, F7 ESC[18~
 *   ESC O <글자>                (SS3)  xterm 계열 F1~F4. F2는 ESC O Q
 *   ESC [ [ <글자>                     리눅스 콘솔 F1~F5. F2는 ESC [ [ B */
static int read_escape(void)
{
    unsigned char a, b;
    int param = 0, first = 1;

    if (read(STDIN_FILENO, &a, 1) != 1)
        return K_NONE;
    if (a == 'O') {
        if (read(STDIN_FILENO, &b, 1) != 1)
            return K_NONE;
        return b == 'Q' ? K_TIMELINE : K_NONE;
    }
    if (a != '[')
        return K_NONE;
    if (read(STDIN_FILENO, &b, 1) != 1)
        return K_NONE;
    if (b == '[') {
        if (read(STDIN_FILENO, &b, 1) != 1)
            return K_NONE;
        return b == 'B' ? K_TIMELINE : K_NONE;
    }
    /* 숫자와 ';'가 이어지다가 0x40~0x7E 글자 하나로 끝난다. 첫 숫자만 쓴다 (ESC[1;5C도 오른쪽) */
    while ((b >= '0' && b <= '9') || b == ';') {
        if (b == ';')
            first = 0;
        else if (first && param < 1000)
            param = param * 10 + (b - '0');
        if (read(STDIN_FILENO, &b, 1) != 1)
            return K_NONE;
    }
    switch (b) {
    case 'A':
        return K_UP;
    case 'B':
        return K_DOWN;
    case 'C':
        return K_RIGHT;
    case 'D':
        return K_LEFT;
    case '~':
        if (param == 3)
            return K_DELETE;
        if (param == 12 || param == 18)
            return K_TIMELINE;
        return K_NONE;
    default:
        return K_NONE;
    }
}
int read_line(const char *prompt, char *out, size_t cap)
{
    if (!prompt)
        prompt = "safesh> ";
    if (!out || cap < 2)
        return -1;
    setlocale(LC_CTYPE, "");
    struct termios old, t;
    if (tcgetattr(STDIN_FILENO, &old) < 0) // 현재 설정 저장
        return -1;
    t = old;
    t.c_lflag &= ~(ICANON | ECHO | ISIG); // ISIG꺼서 시그널이 아닌 바이트로 오게함
    t.c_iflag &= ~(IXON | ICRNL);         // ICRNL: enter가 \r 그대로 옴
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSADRAIN, &t) < 0)
        return -1;
    size_t len = 0, cur = 0; // cur : 다음 글자가 들어갈 자리 번호
    out[0] = 0;              // 지금까지 친 글자를 담아두는 배열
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
            break; //루프 끝
        }
        if (c == 3) { // ctrl + C
            len = cur = 0;
            out[0] = 0;
            result = -2;
            break;
        }
        if (c == 4) { // ctrl + D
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
            int key = read_escape();
            if (key == K_LEFT) // 좌즉 키 누르면 cur--
                cur = previous(out, cur);
            else if (key == K_RIGHT)
                cur = following(out, cur, len);
            else if (key == K_UP && hcount) {
                if (histidx == hcount)
                    snprintf(scratch, sizeof scratch, "%s", out);
                if (histidx > 0)
                    histidx--;
                snprintf(out, cap, "%s", history[histidx]);
                len = cur = strlen(out);
            } else if (key == K_DOWN && histidx < hcount) {
                histidx++;
                snprintf(out, cap, "%s", histidx == hcount ? scratch : history[histidx]);
                len = cur = strlen(out);
            } else if (key == K_DELETE && cur < len) {
                size_t end = following(out, cur, len);
                memmove(out + cur, out + end, len - end + 1);
                len -= end - cur;
            } else if (key == K_TIMELINE) {
                len = cur = 0;
                out[0] = 0;
                result = LINE_TIMELINE;
                break;
            }
        } else if (c == '\t') { // 탭: 자동완성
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
            /* bash처럼: 후보들의 공통 앞부분이 지금 입력보다 길면 거기까지 채운다.
             * 예) notes1, notes2가 있을 때 "no" + Tab → "notes". 후보가 1개면 그 이름 전체.
             * 128개를 꽉 채웠으면 잘린 목록이라 공통 부분을 믿을 수 없어 채우지 않는다. */
            size_t common = n < 128 ? complete_common_prefix(choices, n) : 0;
            if (common > pn && strncmp(choices[0], prefix, pn) == 0) {
                insert(out, &len, &cur, cap, choices[0] + pn, common - pn);
            } else if (n > 1) { // 더 채울 게 없으면 목록을 보여 준다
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
    /* 힌트 줄을 지우고 나간다. 안 지우면 명령 출력이 힌트 글자 위에 겹쳐 찍혀 찌꺼기가 남는다 */
    draw(prompt, out, len, len, NULL);
    tcsetattr(STDIN_FILENO, TCSADRAIN, &old);
    printf("\n");
    fflush(stdout);
    // 명령들 기록 저장
    if (result >= 0 && len && (hcount == 0 || strcmp(history[hcount - 1], out) != 0)) {
        if (hcount == 50) {
            memmove(history, history + 1, 49 * sizeof history[0]);
            hcount = 49;
        }
        snprintf(history[hcount++], MAX_LINE, "%s", out);
    }
    return result;
}
