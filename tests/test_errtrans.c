/*
 * test_errtrans.c — errtrans.c 혼자 테스트 (D용)
 *
 * 실행: make test   또는   ./build/test_errtrans   (레포 최상위에서. data/errors.tsv를 읽는다)
 * 스켈레톤 상태에서는 대부분 FAIL이 정상이다. ①부터 채우며 PASS로 바꾼다.
 */
#include <stdio.h>
#include <string.h>
#include "errtrans.h"

static int total, pass;

static void check(int ok, const char *name)
{
    total++;
    if (ok)
        pass++;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

/* ① 사전 읽기 */
static void test_load(void)
{
    check(err_load("data/errors.tsv") >= 5, "① errors.tsv에서 5종 이상 읽기");
    check(err_load("data/없는파일.tsv") == -1, "① 없는 파일이면 -1");
    err_load("data/errors.tsv"); /* 뒤 테스트용으로 다시 읽어 둠 */
}

/* ② 사전 대조 */
static void test_explain(void)
{
    char out[256];
    struct {
        const char *err;
        int status;
        int want;        /* 기대 반환값 */
        const char *has; /* 설명에 들어 있어야 할 말 (want==1일 때) */
    } cases[] = {
        {"cat: nope.txt: No such file or directory\n", 1, 1, "없어요"},
        {"bash: ./a.sh: Permission denied\n", 126, 1, "권한"},
        {"cat: src: Is a directory\n", 1, 1, "폴더예요"},
        {"rmdir: failed to remove 'd': Directory not empty\n", 1, 1, "비어 있지 않아요"},
        {"cd: a.txt: Not a directory\n", 1, 1, "파일이에요"},
        {"something weird happened\n", 1, 0, NULL},                    /* 모르는 에러 */
        {"cat: x: No such file or directory\n", 0, 0, NULL},          /* 성공이면 번역 안 함 */
        {"a: Permission denied\nb: No such file or directory\n", 1, 1, "없어요"}, /* 마지막 것 */
    };
    int n = sizeof cases / sizeof cases[0];

    for (int i = 0; i < n; i++) {
        int r = err_explain(cases[i].err, cases[i].status, out, sizeof out);
        int ok = (r == cases[i].want) && (cases[i].has == NULL || strstr(out, cases[i].has));
        char name[128];
        snprintf(name, sizeof name, "② explain #%d (%.30s...)", i, cases[i].err);
        check(ok, name);
    }
}

/* ③ 마지막 N바이트 보관 */
static void test_tail(void)
{
    char buf[8]; /* 글자 7개까지 */
    size_t len = 0;

    buf[0] = '\0';
    err_keep_tail(buf, sizeof buf, &len, "abcde", 5);
    check(strcmp(buf, "abcde") == 0 && len == 5, "③ 넘치지 않으면 그대로");
    err_keep_tail(buf, sizeof buf, &len, "XYZ", 3);
    check(strcmp(buf, "bcdeXYZ") == 0 && len == 7, "③ 넘치면 앞을 버림");
    err_keep_tail(buf, sizeof buf, &len, "0123456789", 10);
    check(strcmp(buf, "3456789") == 0 && len == 7, "③ 한 번에 cap보다 크게 들어와도 마지막만");
}

/* ④ 화면 프로그램 예외 */
static void test_capture(void)
{
    check(err_should_capture("ls") == 1, "④ ls는 가로챔");
    check(err_should_capture("vim") == 0, "④ vim은 안 가로챔");
    check(err_should_capture("/usr/bin/top") == 0, "④ 경로가 붙은 top도 안 가로챔");
}

/* ⑤ 오타 제안 */
static void test_suggest(void)
{
    const char *const cands[] = {"ls", "cat", "grep", "mkdir", "rm", "cd"};
    int n = sizeof cands / sizeof cands[0];
    char out[32];

    check(err_suggest("sl", cands, n, out, sizeof out) == 1 && strcmp(out, "ls") == 0, "⑤ sl → ls");
    check(err_suggest("grpe", cands, n, out, sizeof out) == 1 && strcmp(out, "grep") == 0,
          "⑤ grpe → grep");
    check(err_suggest("mkdri", cands, n, out, sizeof out) == 1 && strcmp(out, "mkdir") == 0,
          "⑤ mkdri → mkdir");
    check(err_suggest("python", cands, n, out, sizeof out) == 0, "⑤ 너무 다르면 제안 없음");
}

int main(void)
{
    test_load();
    test_explain();
    test_tail();
    test_capture();
    test_suggest();
    err_free();
    printf("\n%d / %d 통과\n", pass, total);
    return pass == total ? 0 : 1;
}
