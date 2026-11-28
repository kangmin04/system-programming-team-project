/* parse.c — 입력 한 줄을 Pipeline 구조체로 바꾸는 파서 (F1)
 *
 * 예: ls -l *.c | grep main > out.txt
 *   cmds[0] = { argv = {"ls", "-l", "a.c", "b.c", NULL} }
 *   cmds[1] = { argv = {"grep", "main", NULL}, out = "out.txt", append = 0 }
 *   n = 2
 *
 * 순서
 *   1. next_token()이 줄을 왼쪽부터 읽으며 단어, |, <, >, >> 를 하나씩 잘라 준다.
 *   2. 단어는 ~ 와 *, ?, [ ] 를 펼친 뒤(expand) pl->buf에 복사하고 그 주소를 argv에 넣는다.
 *   3. | 를 만나면 다음 Cmd로, < > >> 를 만나면 바로 뒤 단어를 in / out에 넣는다.
 *
 * 팀 규칙(contract): Pipeline 안의 모든 문자열은 pl->buf를 가리킨다. malloc은 쓰지 않는다.
 * (glob()이 안에서 잡는 메모리는 globfree()로 바로 돌려준다.)
 */
#define _GNU_SOURCE /* glob.h의 GLOB_TILDE 등 */
#include "shell.h"

#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum token { T_WORD, T_PIPE, T_IN, T_OUT, T_APPEND, T_END, T_ERR };

/* 단어 하나. quoted가 1이면 따옴표나 \ 가 들어 있었다는 뜻이라 * ~ 를 펼치지 않는다 */
struct word {
    char text[MAX_LINE];
    int quoted;
};

/* pl->buf에 문자열을 차례로 쌓는 도구. p는 다음에 쓸 자리, end는 buf의 끝 */
struct writer {
    char *p;
    char *end;
};

static char errmsg[160];

static void set_err(const char *msg)
{
    snprintf(errmsg, sizeof errmsg, "%s", msg);
}

const char *parse_errmsg(void)
{
    return errmsg;
}

/* ---------------------------------------------------------------------------
 * 1단계: 토큰 자르기
 * ------------------------------------------------------------------------- */

/* *sp부터 토큰 하나를 읽고 *sp를 그 뒤로 옮긴다. 단어면 w에 글자를 채운다. */
static enum token next_token(const char **sp, struct word *w)
{
    const char *s = *sp;
    size_t n = 0;
    char q = 0; /* 지금 열려 있는 따옴표 (' 또는 "), 없으면 0 */

    while (*s == ' ' || *s == '\t')
        s++;

    switch (*s) {
    case '\0':
        *sp = s;
        return T_END;
    case '|':
        *sp = s + 1;
        return T_PIPE;
    case '<':
        *sp = s + 1;
        return T_IN;
    case '>':
        if (s[1] == '>') {
            *sp = s + 2;
            return T_APPEND;
        }
        *sp = s + 1;
        return T_OUT;
    }

    w->quoted = 0;
    for (; *s != '\0'; s++) {
        char c = *s;

        if (q) { /* 따옴표 안: 닫는 따옴표 말고는 전부 글자 */
            if (c == q) {
                q = 0;
                continue;
            }
            if (q == '"' && c == '\\' && (s[1] == '"' || s[1] == '\\'))
                c = *++s;                   /* "a\"b" → a"b */
        } else if (c == '\'' || c == '"') { /* 따옴표 시작 */
            q = c;
            w->quoted = 1;
            continue;
        } else if (c == '\\' && s[1] != '\0') { /* \x → x 한 글자 (\  로 공백도 넣을 수 있다) */
            c = *++s;
            w->quoted = 1;
        } else if (strchr(" \t|<>", c)) { /* 단어 끝 */
            break;
        } else if (c == ';' || c == '&') {
            /* "rm a; ls"에서 ;가 rm의 인자로 들어가면 엉뚱한 파일을 찾는다. 아예 막는다. */
            set_err("; 와 & (&&) 는 아직 지원하지 않아요. 명령을 한 줄에 하나씩 입력해 주세요.");
            return T_ERR;
        }

        if (n + 1 >= sizeof w->text) {
            set_err("단어가 너무 길어요.");
            return T_ERR;
        }
        w->text[n++] = c;
    }

    if (q) {
        set_err(q == '"' ? "큰따옴표(\")가 닫히지 않았어요." : "작은따옴표(')가 닫히지 않았어요.");
        return T_ERR;
    }
    w->text[n] = '\0';
    *sp = s;
    return T_WORD;
}

/* ---------------------------------------------------------------------------
 * 2단계: 펼치기(~, *) 와 pl->buf에 복사하기
 * ------------------------------------------------------------------------- */

/* s를 buf에 복사하고 복사본 주소를 돌려준다. 자리가 모자라면 NULL */
static char *put(struct writer *o, const char *s)
{
    size_t len = strlen(s) + 1;
    char *start = o->p;

    if ((size_t)(o->end - o->p) < len) {
        set_err("명령이 너무 길어요.");
        return NULL;
    }
    memcpy(o->p, s, len);
    o->p += len;
    return start;
}

/* 맨 앞의 ~ 또는 ~/ 를 $HOME으로 바꿔 out에 쓴다. 바꿀 게 없으면 그대로 복사한다.
 * (~user 형태는 지원하지 않고 그대로 둔다) */
static int expand_tilde(const struct word *w, char *out, size_t cap)
{
    const char *home = getenv("HOME");
    int r;

    if (!w->quoted && w->text[0] == '~' && (w->text[1] == '\0' || w->text[1] == '/') && home)
        r = snprintf(out, cap, "%s%s", home, w->text + 1);
    else
        r = snprintf(out, cap, "%s", w->text);

    if (r < 0 || (size_t)r >= cap) {
        set_err("단어가 너무 길어요.");
        return -1;
    }
    return 0;
}

static int has_wildcard(const struct word *w, const char *text)
{
    return !w->quoted && strpbrk(text, "*?[") != NULL;
}

/* argv 끝에 문자열 하나를 붙인다 */
static int push_arg(Cmd *c, int *argc, const char *s, struct writer *o)
{
    char *p;

    if (*argc >= MAX_ARGS - 1) { /* 끝의 NULL 자리는 남긴다 */
        set_err("인자가 너무 많아요. (명령 하나에 최대 63개)");
        return -1;
    }
    p = put(o, s);
    if (p == NULL)
        return -1;
    c->argv[(*argc)++] = p;
    return 0;
}

/* 단어 하나를 펼쳐서 argv에 붙인다. *.c 처럼 여러 파일로 펼쳐지면 여러 개가 붙는다.
 * 맞는 파일이 없으면 bash처럼 *.c 글자 그대로 붙인다 (GLOB_NOCHECK). */
static int add_word(Cmd *c, int *argc, const struct word *w, struct writer *o)
{
    char text[MAX_LINE * 2];
    glob_t g;
    int r = 0;

    if (expand_tilde(w, text, sizeof text) < 0)
        return -1;
    if (!has_wildcard(w, text))
        return push_arg(c, argc, text, o);

    if (glob(text, GLOB_NOCHECK, NULL, &g) != 0) {
        globfree(&g);
        return push_arg(c, argc, text, o); /* 펼치기에 실패하면 글자 그대로 */
    }
    for (size_t i = 0; i < g.gl_pathc && r == 0; i++)
        r = push_arg(c, argc, g.gl_pathv[i], o);
    globfree(&g);
    return r;
}

/* < > >> 뒤의 파일 이름. 펼친 결과가 정확히 파일 하나일 때만 받는다 */
static char *redirect_target(const struct word *w, struct writer *o)
{
    char text[MAX_LINE * 2];
    glob_t g;
    char *p;

    if (expand_tilde(w, text, sizeof text) < 0)
        return NULL;
    if (!has_wildcard(w, text))
        return put(o, text);

    if (glob(text, GLOB_NOCHECK, NULL, &g) != 0) {
        globfree(&g);
        return put(o, text);
    }
    if (g.gl_pathc != 1) {
        /* 패턴이 길면 앞 60바이트만 보여 준다 */
        snprintf(errmsg, sizeof errmsg, "'%.60s'에 맞는 파일이 %zu개라 어느 파일인지 모르겠어요.",
                 text, g.gl_pathc);
        globfree(&g);
        return NULL;
    }
    p = put(o, g.gl_pathv[0]);
    globfree(&g);
    return p;
}

/* ---------------------------------------------------------------------------
 * 3단계: 토큰을 하나씩 받아 Pipeline 채우기
 * ------------------------------------------------------------------------- */
int parse_line(const char *line, Pipeline *pl)
{
    struct word w;
    struct writer o;
    const char *s = line;
    enum token t;
    Cmd *c;
    int argc = 0;

    memset(pl, 0, sizeof *pl); /* argv가 전부 NULL로 시작 → 끝의 NULL이 저절로 생긴다 */
    o.p = pl->buf;
    o.end = pl->buf + sizeof pl->buf;
    c = &pl->cmds[0];
    errmsg[0] = '\0';

    if (line == NULL)
        return PARSE_EMPTY;
    if (strlen(line) >= MAX_LINE) {
        set_err("한 줄이 너무 길어요.");
        goto fail;
    }
    // next_token(&s,&w) : s위치부터 토큰하나를잘라 w에 담고 s를 그 뒤로 옮김
    while ((t = next_token(&s, &w)) != T_END) {
        if (t == T_ERR)
            goto fail;

        if (t == T_WORD) {
            if (add_word(c, &argc, &w, &o) < 0)
                goto fail;

        } else if (t == T_PIPE) { /* 다음 명령으로 */
            if (argc == 0) {
                set_err("| 앞에 명령이 없어요.");
                goto fail;
            }
            if (pl->n + 1 >= MAX_CMDS) {
                set_err("파이프(|)로 이을 수 있는 명령은 16개까지예요.");
                goto fail;
            }
            pl->n++;
            c = &pl->cmds[pl->n];
            argc = 0;

        } else { /* < > >> : 바로 뒤 단어가 파일 이름 */
            enum token kind = t;
            char *target;

            t = next_token(&s, &w);
            if (t == T_ERR)
                goto fail;
            if (t != T_WORD) {
                set_err(kind == T_IN ? "< 뒤에 읽을 파일 이름이 없어요."
                                     : "> 뒤에 저장할 파일 이름이 없어요.");
                goto fail;
            }
            target = redirect_target(&w, &o);
            if (target == NULL)
                goto fail;
            if (kind == T_IN) {
                c->in = target;
            } else {
                c->out = target;
                c->append = (kind == T_APPEND);
            }
        }
    }

    if (argc == 0) {
        if (pl->n == 0 && c->in == NULL && c->out == NULL)
            return PARSE_EMPTY; /* 빈 줄, 공백뿐인 줄 */
        set_err(pl->n > 0 ? "| 뒤에 명령이 없어요." : "명령 이름 없이 < > 만 있어요.");
        goto fail;
    }
    pl->n++;
    return PARSE_OK;

fail:
    pl->n = 0;
    return PARSE_ERR;
}
