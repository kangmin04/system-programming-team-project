/* test_timeline.c — 타임라인(F7) 테스트 (화면 없이 목록 읽기와 되돌리기만)
 *
 * 김강민님의 진짜 undo.c와 함께 빌드한다 (레포 루트에서):
 *   gcc -std=c11 -Wall -Wextra -Iinclude -pthread src/tui_timeline.c src/undo.c \
 *       tests/test_timeline.c -o build/test_timeline -lncursesw
 *   ./build/test_timeline
 *
 * 임시 폴더 안에서만 파일을 만들고 지운다. SAFESH_HOME도 그 안을 쓴다.
 * 진짜 undo_plan → undo_backup → (명령 실행) 순서로 변경을 만들고, 타임라인으로 되돌린다.
 */
#define _GNU_SOURCE
#include "timeline.h"
#include "undo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

static struct timeline_entry L[TL_MAX];

static void put(const char *name, const char *text)
{
    FILE *f = fopen(name, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static int exists(const char *name)
{
    struct stat st;
    return lstat(name, &st) == 0;
}

/* 파서 대신 공백으로만 잘라 Pipeline을 만든다 (test_undo.c와 같은 방식) */
static void mk(Pipeline *pl, const char *line)
{
    int argc = 0;
    Cmd *c = &pl->cmds[0];

    memset(pl, 0, sizeof *pl);
    snprintf(pl->buf, sizeof pl->buf, "%s", line);
    pl->n = 1;
    for (char *t = strtok(pl->buf, " "); t; t = strtok(NULL, " ")) {
        if (strcmp(t, ">") == 0)
            c->out = strtok(NULL, " ");
        else
            c->argv[argc++] = t;
    }
}

/* 분석 → 백업 → 실행. 셸의 메인 루프가 하는 일을 흉내 낸다 */
static int run(const char *line)
{
    static UndoPlan plan;
    Pipeline pl;
    int id;

    mk(&pl, line);
    undo_plan(&pl, &plan);
    id = undo_backup(&plan, line);
    if (id >= 0 && system(line) == -1)
        return -1;
    return id;
}

static void test_empty(void)
{
    CHECK(timeline_load(L, TL_MAX) == 0, "저널이 없으면 0개");
    CHECK(timeline_undo_to(1) == 0, "되돌릴 게 없으면 0개");
}

static void test_list_and_undo(void)
{
    int n;

    put("a", "A");
    put("b", "B");
    run("cp a c");      /* #1 새로 생김 1 */
    run("rm a b");      /* #2 지움 2 */
    run("echo x > b2"); /* #3 새로 생김 1 */

    n = timeline_load(L, TL_MAX);
    CHECK(n == 3, "변경 3개");
    CHECK(n == 3 && L[0].id == 3 && L[1].id == 2 && L[2].id == 1, "최신순 (#3, #2, #1)");
    CHECK(n == 3 && L[1].count == 2 && L[1].kinds[0] == 2, "#2는 지움 2개로 묶임");
    CHECK(n == 3 && strcmp(L[1].line, "rm a b") == 0, "명령줄 그대로");
    CHECK(n == 3 && strstr(L[1].paths[0], "/a") != NULL && strstr(L[1].paths[1], "/b") != NULL,
          "바뀐 파일 경로 (절대 경로)");
    CHECK(n == 3 && L[0].when > 0, "시각이 들어 있음");

    /* 가운데(#2)까지 되돌리기 → #3, #2 두 개 */
    CHECK(timeline_undo_to(2) == 2, "#2까지 되돌리면 2개");
    CHECK(exists("a") && exists("b") && !exists("b2") && exists("c"),
          "a, b 복구, b2 삭제, c 그대로");
    n = timeline_load(L, TL_MAX);
    CHECK(n == 1 && L[0].id == 1, "남은 것은 #1 하나");

    /* 되돌린 뒤 새 변경 → 번호는 이어서 */
    run("rm c"); /* #4 */
    n = timeline_load(L, TL_MAX);
    CHECK(n == 2 && L[0].id == 4 && L[1].id == 1, "되돌린 뒤 새 변경 (#4, #1)");

    /* 가장 오래된 것까지 */
    CHECK(timeline_undo_to(1) == 2, "#1까지 되돌리면 2개");
    CHECK(!exists("c"), "cp a c도 되돌려져 c 없음");
    CHECK(timeline_load(L, TL_MAX) == 0, "모두 되돌려서 0개");
}

static void test_bad_lines(void)
{
    char path[1200];
    FILE *f;

    snprintf(path, sizeof path, "%s/journal", getenv("SAFESH_HOME"));
    f = fopen(path, "a");
    if (f == NULL)
        return;
    fputs("이상한 줄\n", f);
    fputs("99\tundo\tDEL\n", f); /* 칸 모자람 */
    fputs("\n", f);
    fclose(f);
    CHECK(timeline_load(L, TL_MAX) == 0, "깨진 줄은 건너뜀");
}

int main(void)
{
    char dir[] = "/tmp/test_timeline_XXXXXX", home[600], cmd[700];

    if (mkdtemp(dir) == NULL || chdir(dir) != 0) {
        perror("임시 폴더");
        return 1;
    }
    snprintf(home, sizeof home, "%s/.safesh", dir);
    setenv("SAFESH_HOME", home, 1);

    test_empty();
    test_list_and_undo();
    test_bad_lines();

    printf("test_timeline: %d PASS, %d FAIL\n", pass, fail);
    if (chdir("/") == 0) {
        snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
        if (system(cmd) != 0)
            fprintf(stderr, "임시 폴더 정리 실패: %s\n", dir);
    }
    return fail ? 1 : 0;
}
