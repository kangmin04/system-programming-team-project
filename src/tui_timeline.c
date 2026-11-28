/* tui_timeline.c — F7 변경 타임라인
 *
 * 화면 예:
 *    변경 타임라인                  위/아래 이동  Enter 여기까지 되돌리기  q 닫기
 *
 *  > #12  11/23 09:41  rm -rf project/                       지움 12
 *    #11  11/23 09:40  cp a.c b.c                            내용 바뀜 1
 *    #10  11/23 09:38  echo hi > note.txt                    새로 생김 1
 *  ──────────────────────────────────────────────────────────────────
 *    바뀐 파일: /home/u/project, ...
 *
 * 순서
 *   1. timeline_load : 저널을 읽어 아직 안 되돌린 변경 목록을 만든다 (파일만 읽음)
 *   2. timeline_pick : ncursesw로 목록을 보여 주고 하나를 고르게 한다
 *   3. timeline_undo_to : undo_last()를 고른 번호까지 반복한다 (되돌리기 자체는 undo.c 몫)
 *
 * 저널 형식 (undo.h 주석과 같음, 탭으로 구분)
 *   <번호> undo <종류> <순서> <시각> <원래경로> <목적지|-> <명령줄>
 *   <번호> undone <시각>
 * "아직 안 되돌린 것"을 고르는 규칙도 undo.c의 last_active_id()와 똑같이 스택으로 한다.
 */
#define _GNU_SOURCE /* wcwidth, localtime_r */
#include "timeline.h"
#include "undo.h"

#include <curses.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

#define JBUF 4096 /* 저널 한 줄, 경로 버퍼 */

static const char *KIND_JOURNAL[4] = {"DEL", "MOVE", "NEW", "MOD"};
static const char *KIND_KOREAN[4] = {"지움", "옮김", "새로 생김", "내용 바뀜"};

/* ---------------------------------------------------------------------------
 * 1단계: 저널 읽기
 * ------------------------------------------------------------------------- */

/* undo.c와 같은 자리: $SAFESH_HOME/journal, 없으면 ~/.safesh/journal */
static int journal_path(char *out, size_t cap)
{
    const char *e = getenv("SAFESH_HOME");
    const char *h = getenv("HOME");
    int n;

    if (e && *e)
        n = snprintf(out, cap, "%s/journal", e);
    else if (h)
        n = snprintf(out, cap, "%s/.safesh/journal", h);
    else
        return -1;
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* 탭 자리에 '\0'을 넣어 칸을 나눈다. 칸 수를 돌려준다 */
static int split_tabs(char *line, char *f[], int max)
{
    int n = 0;

    line[strcspn(line, "\n")] = '\0';
    f[n++] = line;
    for (char *p = line; *p != '\0' && n < max; p++) {
        if (*p == '\t') {
            *p = '\0';
            f[n++] = p + 1;
        }
    }
    return n;
}

static int kind_of(const char *name)
{
    for (int k = 0; k < 4; k++)
        if (strcmp(name, KIND_JOURNAL[k]) == 0)
            return k;
    return -1;
}

/* undo 줄 하나를 그 번호의 변경에 더한다 */
static void add_change(struct timeline_entry *t, char *f[])
{
    int k = kind_of(f[2]);

    if (k >= 0)
        t->kinds[k]++;
    if (t->count < TL_SHOW_PATHS)
        snprintf(t->paths[t->count], TL_PATH, "%s", f[5]);
    t->count++;
}

int timeline_load(struct timeline_entry *out, int max)
{
    /* stack[0]이 가장 오래된 것, stack[top-1]이 가장 최근 것. undo.c의 스택과 같은 규칙 */
    static struct timeline_entry stack[TL_MAX];
    char jp[JBUF], line[JBUF], *f[8];
    int top = 0;
    FILE *fp;

    if (journal_path(jp, sizeof jp) < 0)
        return -1;
    fp = fopen(jp, "r");
    if (fp == NULL)
        return 0; /* 저널이 없다 = 아직 아무것도 백업한 적 없다 */

    while (fgets(line, sizeof line, fp) != NULL) {
        int nf = split_tabs(line, f, 8);
        int id;

        if (nf < 2)
            continue;
        id = atoi(f[0]);

        if (strcmp(f[1], "undone") == 0) { /* 되돌린 것 → 맨 위에서 뺀다 */
            if (top > 0 && stack[top - 1].id == id)
                top--;
            continue;
        }
        if (strcmp(f[1], "undo") != 0 || nf < 8)
            continue; /* 모르는 줄은 건너뛴다 */

        if (top == 0 || stack[top - 1].id != id) { /* 새 번호 → 위에 쌓는다 */
            if (top == TL_MAX) { /* 꽉 차면 가장 오래된 것을 버린다 */
                memmove(stack, stack + 1, sizeof stack[0] * (TL_MAX - 1));
                top--;
            }
            memset(&stack[top], 0, sizeof stack[top]);
            stack[top].id = id;
            stack[top].when = atol(f[4]);
            snprintf(stack[top].line, sizeof stack[top].line, "%s", f[7]);
            top++;
        }
        add_change(&stack[top - 1], f);
    }
    fclose(fp);

    /* 최신순으로 뒤집어 돌려준다 */
    int n = top < max ? top : max;
    for (int i = 0; i < n; i++)
        out[i] = stack[top - 1 - i];
    return n;
}

/* ---------------------------------------------------------------------------
 * 2단계: 화면 (ncursesw)
 * ------------------------------------------------------------------------- */

/* 화면 칸 수(cols)에 맞게 자른다. 한글은 한 글자가 3바이트, 화면 2칸이라 바이트로 자르면 깨진다 */
static void fit(const char *s, int cols, char *out, size_t cap)
{
    mbstate_t st;
    size_t used = 0;
    int w = 0;

    memset(&st, 0, sizeof st);
    while (*s != '\0') {
        wchar_t wc;
        size_t len = mbrtowc(&wc, s, strlen(s), &st);
        int cw;

        if (len == (size_t)-1 || len == (size_t)-2 || len == 0) { /* 깨진 글자는 ?로 */
            wc = L'?';
            len = 1;
            memset(&st, 0, sizeof st);
        }
        cw = wcwidth(wc);
        if (cw < 0)
            cw = 1;
        if (w + cw > cols || used + len + 1 > cap)
            break;
        memcpy(out + used, s, len);
        used += len;
        w += cw;
        s += len;
    }
    out[used] = '\0';
}

/* "11/23 09:41" */
static void fmt_time(long when, char *out, size_t cap)
{
    time_t t = (time_t)when;
    struct tm tm;

    if (localtime_r(&t, &tm) == NULL)
        snprintf(out, cap, "--/-- --:--");
    else
        strftime(out, cap, "%m/%d %H:%M", &tm);
}

/* "지움 12" 또는 "지움 2, 새로 생김 1" */
static void fmt_kinds(const struct timeline_entry *e, char *out, size_t cap)
{
    size_t used = 0;

    out[0] = '\0';
    for (int k = 0; k < 4; k++) {
        if (e->kinds[k] == 0)
            continue;
        int r = snprintf(out + used, cap - used, "%s%s %d", used ? ", " : "", KIND_KOREAN[k],
                         e->kinds[k]);
        if (r < 0 || (size_t)r >= cap - used)
            break;
        used += r;
    }
}

/* 한 줄 그리기: "> #12  11/23 09:41  rm -rf project/        지움 12" */
static void draw_row(int y, const struct timeline_entry *e, int selected)
{
    char when[32], kinds[96], head[64], cmd[MAX_LINE];
    int kinds_w = 22; /* 오른쪽 '종류' 칸 너비 */
    int cmd_w;

    fmt_time(e->when, when, sizeof when);
    fmt_kinds(e, kinds, sizeof kinds);
    snprintf(head, sizeof head, "%s #%-4d %s  ", selected ? ">" : " ", e->id, when);

    cmd_w = COLS - 22 - kinds_w - 2; /* 22 = head 칸 너비 */
    if (cmd_w < 10)
        cmd_w = 10;
    fit(e->line, cmd_w, cmd, sizeof cmd);

    if (selected)
        attron(A_REVERSE);
    move(y, 0);
    clrtoeol();
    mvaddstr(y, 1, head);
    mvaddstr(y, 23, cmd);
    if (COLS > kinds_w + 2) {
        char k[96];
        fit(kinds, kinds_w, k, sizeof k);
        mvaddstr(y, COLS - kinds_w - 1, k);
    }
    if (selected) {
        mvchgat(y, 0, -1, A_REVERSE, 0, NULL); /* 줄 끝까지 반전 */
        attroff(A_REVERSE);
    }
}

/* 아래쪽 상세: 고른 변경의 파일들 */
static void draw_detail(int y, const struct timeline_entry *e)
{
    char buf[TL_PATH + 32], shown[TL_PATH + 32];

    move(y, 0);
    clrtobot();
    mvhline(y, 0, ACS_HLINE, COLS);
    mvaddstr(y + 1, 1, "바뀐 파일:");
    for (int i = 0; i < e->count && i < TL_SHOW_PATHS && y + 2 + i < LINES - 1; i++) {
        snprintf(buf, sizeof buf, "  %s", e->paths[i]);
        fit(buf, COLS - 2, shown, sizeof shown);
        mvaddstr(y + 2 + i, 1, shown);
    }
    if (e->count > TL_SHOW_PATHS) {
        snprintf(buf, sizeof buf, "  외 %d개", e->count - TL_SHOW_PATHS);
        mvaddstr(y + 2 + TL_SHOW_PATHS, 1, buf);
    }
}

static void draw(const struct timeline_entry *e, int n, int sel, int first, const char *msg)
{
    int list_y = 2;
    int list_h = LINES - list_y - 6; /* 아래 6줄은 상세 칸 */

    if (list_h < 1)
        list_h = 1;
    erase();
    attron(A_BOLD);
    mvaddstr(0, 1, "변경 타임라인");
    attroff(A_BOLD);
    if (COLS > 60)
        mvaddstr(0, COLS - 50, "위/아래 이동  Enter 여기까지 되돌리기  q 닫기");

    for (int i = 0; i < list_h && first + i < n; i++)
        draw_row(list_y + i, &e[first + i], first + i == sel);
    draw_detail(list_y + list_h, &e[sel]);

    if (msg) {
        attron(A_BOLD);
        mvaddstr(LINES - 1, 1, msg);
        attroff(A_BOLD);
    }
    refresh();
}

/* 키 하나 읽기. 터미널마다 방향키를 ESC [ B 또는 ESC O B 로 보내서,
 * ncurses가 못 알아본 경우를 위해 직접 한 번 더 풀어 본다. */
static int read_key(void)
{
    int ch = getch();
    int c1, c2;

    if (ch != 27)
        return ch;
    timeout(50); /* ESC 뒤 글자가 50ms 안에 안 오면 그냥 ESC */
    c1 = getch();
    c2 = (c1 == '[' || c1 == 'O') ? getch() : ERR;
    timeout(-1);
    switch (c2) {
    case 'A':
        return KEY_UP;
    case 'B':
        return KEY_DOWN;
    case 'H':
        return KEY_HOME;
    case 'F':
        return KEY_END;
    default:
        return 27;
    }
}

int timeline_pick(const struct timeline_entry *e, int n)
{
    int sel = 0, first = 0, result = -1;
    char ask[160];

    if (n <= 0)
        return -1;

    setlocale(LC_ALL, ""); /* 한글 폭 계산(wcwidth)과 ncursesw 출력에 필요 */
    initscr();
    cbreak();             // enter기다리지 않고 한글자씩 바로 받음
    noecho();             // 누른 키 화면에 찍지 않음
    keypad(stdscr, TRUE); /* 방향키를 KEY_UP 같은 값으로 받는다 */
    curs_set(0);          // 커서 숨기기

    for (;;) {
        int list_h = LINES - 2 - 6;
        int ch;

        if (list_h < 1)
            list_h = 1;
        if (sel < first) /* 고른 줄이 화면 밖이면 목록을 민다 */
            first = sel;
        if (sel >= first + list_h)
            first = sel - list_h + 1;
        draw(e, n, sel, first, NULL);

        ch = read_key();
        if ((ch == KEY_UP || ch == 'k') && sel > 0) {
            sel--;
        } else if ((ch == KEY_DOWN || ch == 'j') && sel < n - 1) {
            sel++;
        } else if (ch == KEY_HOME) {
            sel = 0;
        } else if (ch == KEY_END) {
            sel = n - 1;
        } else if (ch == 'q' || ch == 'Q') {
            /* ESC로 닫기는 넣지 않는다: 방향키도 ESC로 시작해서 잘못 닫힐 수 있다 */
            break;
        } else if (ch == '\n' || ch == KEY_ENTER) {
            snprintf(ask, sizeof ask, "최근 변경 %d개(#%d ~ #%d)를 되돌릴까요? (y/n)", sel + 1,
                     e[0].id, e[sel].id);
            draw(e, n, sel, first, ask);
            ch = read_key();
            if (ch == 'y' || ch == 'Y') {
                result = sel;
                break;
            }
        }
        /* KEY_RESIZE 등 나머지는 다시 그리기만 한다 */
    }
    endwin(); /* 원래 셸 화면으로 돌아간다 */
    return result;
}

/* ---------------------------------------------------------------------------
 * 3단계: 되돌리기
 * ------------------------------------------------------------------------- */
int timeline_undo_to(int id)
{
    int count = 0;

    for (;;) {
        int r = undo_last(); /* 가장 최근 것부터 하나씩 */

        if (r < 0)
            return -1; /* 실패 원인은 undo_last가 stderr에 찍는다 */
        if (r == 0)
            break; /* 더 되돌릴 것이 없다 */
        count++;
        if (r <= id) /* 고른 변경까지 되돌렸다 */
            break;
    }
    return count;
}

/* 터미널이 아닐 때(파이프, 테스트)는 목록만 글자로 찍는다 */
static void print_list(const struct timeline_entry *e, int n)
{
    char when[32], kinds[96];

    for (int i = 0; i < n; i++) {
        fmt_time(e[i].when, when, sizeof when);
        fmt_kinds(&e[i], kinds, sizeof kinds);
        printf("#%d  %s  %s  (%s)\n", e[i].id, when, e[i].line, kinds);
    }
}

int timeline_run(void)
{
    static struct timeline_entry list[TL_MAX];
    int n = timeline_load(list, TL_MAX);
    int sel, done;

    if (n < 0) {
        fprintf(stderr, "safesh: 저널 위치를 찾지 못했어요. (HOME이 비어 있어요)\n");
        return 1;
    }
    if (n == 0) {
        fprintf(stderr, "되돌릴 변경이 없어요.\n");
        return 0;
    }
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        print_list(list, n);
        return 0;
    }

    sel = timeline_pick(list, n);
    if (sel < 0)
        return 0; /* 취소 */

    done = timeline_undo_to(list[sel].id);
    if (done < 0) {
        fprintf(stderr, "safesh: 되돌리다가 실패했어요. 위 메시지를 확인해 주세요.\n");
        return 1;
    }
    fprintf(stderr, "↩ 변경 %d개를 되돌렸어요. (#%d ~ #%d)\n", done, list[0].id, list[sel].id);
    return 0;
}
