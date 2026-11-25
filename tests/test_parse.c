/* test_parse.c — 파서(F1) 단위 테스트
 *
 * 빌드와 실행 (레포 루트에서):
 *   gcc -std=c11 -Wall -Wextra -Iinclude src/parse.c tests/test_parse.c -o build/test_parse
 *   ./build/test_parse
 *
 * 펼치기 테스트는 임시 폴더를 만들어 그 안에서 돌린다. 레포 파일은 건드리지 않는다.
 */
#define _GNU_SOURCE
#include "shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int pass, fail;

#define CHECK(cond, name)                                                                          \
    do {                                                                                           \
        if (cond) {                                                                                \
            pass++;                                                                                \
        } else {                                                                                   \
            fail++;                                                                                \
            printf("FAIL  %s  (%s:%d)\n", name, __FILE__, __LINE__);                               \
        }                                                                                          \
    } while (0)

/* argv가 기대한 단어들과 정확히 같고 NULL로 끝나는지 */
static int argv_is(const Cmd *c, const char *const *want)
{
    int i;

    for (i = 0; want[i] != NULL; i++)
        if (c->argv[i] == NULL || strcmp(c->argv[i], want[i]) != 0)
            return 0;
    return c->argv[i] == NULL;
}

/* 모든 문자열이 pl->buf 안을 가리키는지 (팀 규칙: malloc 금지) */
static int all_in_buf(const Pipeline *pl)
{
    const char *lo = pl->buf, *hi = pl->buf + sizeof pl->buf;

    for (int i = 0; i < pl->n; i++) {
        const Cmd *c = &pl->cmds[i];
        for (int j = 0; c->argv[j] != NULL; j++)
            if (c->argv[j] < lo || c->argv[j] >= hi)
                return 0;
        if (c->in && (c->in < lo || c->in >= hi))
            return 0;
        if (c->out && (c->out < lo || c->out >= hi))
            return 0;
    }
    return 1;
}

static void touch(const char *name)
{
    FILE *f = fopen(name, "w");
    if (f)
        fclose(f);
}

static void test_basic(void)
{
    static Pipeline pl;

    /* 1. 명령 하나 */
    CHECK(parse_line("ls", &pl) == PARSE_OK && pl.n == 1 &&
              argv_is(&pl.cmds[0], (const char *[]){"ls", NULL}),
          "명령 하나");

    /* 2. 파이프 3개 + 리다이렉션 (명세서 F1 완료 기준) */
    CHECK(parse_line("ls -l | grep c | wc -l > out.txt", &pl) == PARSE_OK && pl.n == 3 &&
              argv_is(&pl.cmds[0], (const char *[]){"ls", "-l", NULL}) &&
              argv_is(&pl.cmds[1], (const char *[]){"grep", "c", NULL}) &&
              argv_is(&pl.cmds[2], (const char *[]){"wc", "-l", NULL}) &&
              strcmp(pl.cmds[2].out, "out.txt") == 0 && pl.cmds[2].append == 0 && all_in_buf(&pl),
          "파이프 + >");

    /* 3. 기호에 공백이 없어도 따로 뗀다 */
    CHECK(parse_line("ls>out", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"ls", NULL}) &&
              strcmp(pl.cmds[0].out, "out") == 0,
          "ls>out");

    /* 4. < 와 >> */
    CHECK(parse_line("sort < in.txt >> log.txt", &pl) == PARSE_OK &&
              strcmp(pl.cmds[0].in, "in.txt") == 0 && strcmp(pl.cmds[0].out, "log.txt") == 0 &&
              pl.cmds[0].append == 1,
          "< 와 >>");

    /* 5. 따옴표 안의 공백과 기호는 글자 그대로 */
    CHECK(parse_line("echo \"a b\" 'c|d' \"x\\\"y\"", &pl) == PARSE_OK && pl.n == 1 &&
              argv_is(&pl.cmds[0], (const char *[]){"echo", "a b", "c|d", "x\"y", NULL}),
          "따옴표");

    /* 6. 한글 단어 */
    CHECK(parse_line("cat 보고서.txt", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"cat", "보고서.txt", NULL}),
          "한글");

    /* 7. 빈 줄, 공백뿐인 줄 */
    CHECK(parse_line("", &pl) == PARSE_EMPTY, "빈 줄");
    CHECK(parse_line("   \t ", &pl) == PARSE_EMPTY, "공백뿐인 줄");

    /* 8~12. 문법 오류 */
    CHECK(parse_line("ls |", &pl) == PARSE_ERR && pl.n == 0, "ls |");
    CHECK(parse_line("| ls", &pl) == PARSE_ERR, "| ls");
    CHECK(parse_line("ls >", &pl) == PARSE_ERR, "ls >");
    CHECK(parse_line("ls > | wc", &pl) == PARSE_ERR, "ls > | wc");
    CHECK(parse_line("echo \"abc", &pl) == PARSE_ERR && strstr(parse_errmsg(), "닫히지") != NULL,
          "따옴표 안 닫힘");
}

static void test_limits(void)
{
    static Pipeline pl;
    char line[MAX_LINE];
    int n = 0;

    /* 13. 인자 64개 (끝의 NULL 자리가 없다) */
    n = snprintf(line, sizeof line, "echo");
    for (int i = 0; i < 63; i++)
        n += snprintf(line + n, sizeof line - n, " a");
    CHECK(parse_line(line, &pl) == PARSE_ERR, "인자 64개는 오류");

    /* 인자 63개 (echo + 62개)는 된다 */
    n = snprintf(line, sizeof line, "echo");
    for (int i = 0; i < 62; i++)
        n += snprintf(line + n, sizeof line - n, " a");
    CHECK(parse_line(line, &pl) == PARSE_OK && pl.cmds[0].argv[63] == NULL, "인자 63개는 성공");

    /* 명령 17개 */
    n = snprintf(line, sizeof line, "a");
    for (int i = 0; i < 16; i++)
        n += snprintf(line + n, sizeof line - n, " | a");
    CHECK(parse_line(line, &pl) == PARSE_ERR, "명령 17개는 오류");

    /* MAX_LINE은 '\0' 포함이라 1023바이트 줄은 되고, 1024바이트 줄은 오류 */
    {
        static char big[MAX_LINE + 1];
        memset(big, 'x', MAX_LINE - 1);
        big[MAX_LINE - 1] = '\0';
        CHECK(parse_line(big, &pl) == PARSE_OK, "1023바이트 줄은 성공");
        big[MAX_LINE - 1] = 'x';
        big[MAX_LINE] = '\0';
        CHECK(parse_line(big, &pl) == PARSE_ERR, "1024바이트 줄은 오류");
    }
}

static void test_unsupported(void)
{
    static Pipeline pl;

    /* rm a; ls 에서 "a;"가 rm 인자로 들어가지 않게 막는다 */
    CHECK(parse_line("rm a; ls", &pl) == PARSE_ERR, "; 막기");
    CHECK(parse_line("make && ./a.out", &pl) == PARSE_ERR, "&& 막기");
    CHECK(parse_line("sleep 10 &", &pl) == PARSE_ERR, "& 막기");
    /* 따옴표 안의 ; 는 그냥 글자 */
    CHECK(parse_line("echo 'a;b'", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"echo", "a;b", NULL}),
          "따옴표 안 ; 는 허용");
}

static void test_expand(void)
{
    static Pipeline pl;
    char tmpl[] = "/tmp/test_parse.XXXXXX";
    char old[1024];
    char want[1200];

    if (getcwd(old, sizeof old) == NULL || mkdtemp(tmpl) == NULL || chdir(tmpl) != 0) {
        printf("SKIP  펼치기 테스트 (임시 폴더를 못 만듦)\n");
        return;
    }
    touch("a.c");
    touch("b.c");
    touch("x.txt");
    touch(".hidden.c");

    CHECK(parse_line("rm *.c", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"rm", "a.c", "b.c", NULL}) && all_in_buf(&pl),
          "*.c 펼치기 (숨김 파일 제외, 이름순)");
    CHECK(parse_line("ls ?.txt", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"ls", "x.txt", NULL}),
          "? 펼치기");
    CHECK(parse_line("ls *.zzz", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"ls", "*.zzz", NULL}),
          "맞는 파일 없으면 그대로");
    CHECK(parse_line("echo '*.c' \"*.c\" \\*.c", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"echo", "*.c", "*.c", "*.c", NULL}),
          "따옴표나 \\ 가 있으면 안 펼침");
    CHECK(parse_line("cat < *.txt", &pl) == PARSE_OK && strcmp(pl.cmds[0].in, "x.txt") == 0,
          "< 뒤 펼치기 (1개)");
    CHECK(parse_line("cat a.c > *.c", &pl) == PARSE_ERR && strstr(parse_errmsg(), "2개") != NULL,
          "> 뒤가 여러 파일이면 오류");

    setenv("HOME", "/home/tester", 1);
    CHECK(parse_line("cd ~", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"cd", "/home/tester", NULL}),
          "~ 펼치기");
    snprintf(want, sizeof want, "/home/tester/새폴더");
    CHECK(parse_line("mkdir ~/새폴더", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"mkdir", want, NULL}),
          "~/없는폴더 도 펼치기");
    CHECK(parse_line("echo '~' a~b", &pl) == PARSE_OK &&
              argv_is(&pl.cmds[0], (const char *[]){"echo", "~", "a~b", NULL}),
          "따옴표 ~ 와 중간 ~ 는 그대로");

    remove("a.c");
    remove("b.c");
    remove("x.txt");
    remove(".hidden.c");
    if (chdir(old) != 0)
        perror("chdir");
    rmdir(tmpl);
}

int main(void)
{
    test_basic();
    test_limits();
    test_unsupported();
    test_expand();
    printf("test_parse: %d PASS, %d FAIL\n", pass, fail);
    return fail == 0 ? 0 : 1;
}
