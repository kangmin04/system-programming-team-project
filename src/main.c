/*
 * main.c — safesh 메인 루프 (통합)
 *
 * 명령 한 줄이 지나가는 길 (docs/safesh-spec.md "메인 루프")
 *
 *   read_line ─► parse_line ─► run_builtin ─► undo_plan ─► undo_backup ─► exec_pipeline
 *   (입력기)      (파서)        (cd, exit,     (무엇이       (백업 +        (fork/exec)
 *                               되돌리기)      바뀌나)       저널)               │
 *                                                                               ▼
 *                                                          종료 코드 ≠ 0 이면 err_explain
 *
 * 각 단계의 실제 구현은 모듈별 파일에 있다. 이 파일은 순서와 단계 사이의 판단만 정한다.
 */
#define _GNU_SOURCE /* readlink, strdup */

#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "builtin.h"
#include "errtrans.h"
#include "isolate.h"
#include "lineedit.h"
#include "shell.h"
#include "timeline.h"
#include "ui.h"
#include "undo.h"

#define ERRBUF_SIZE 4096 /* F6: stderr 마지막 4KB만 보관 */
#define CMD_DICT_MAX 256 /* 명령어 사전에서 읽는 최대 개수 */

/* 철자 제안(err_suggest)에 쓰는 명령 목록. data/commands.tsv에서 읽는다.
 * PATH 전체를 쓰면 "sl"에 "sh"가 먼저 걸리는 식으로 엉뚱한 제안이 나와서, 초보자가 자주 쓰는 것만 둔다. */
static const char *cmd_names[CMD_DICT_MAX];
static int n_cmds;

/* ---------------------------------------------------------------------------
 * 시작 준비
 * ------------------------------------------------------------------------- */

static void free_commands(void)
{
    for (int i = 0; i < n_cmds; i++)
        free((char *)cmd_names[i]);
    n_cmds = 0;
}

/* 명령어 사전(한 줄에 "명령 이름\t설명")에서 이름만 읽는다.
 * '#'로 시작하는 줄과 빈 줄은 건너뛴다. 반환: 읽은 개수, 파일을 못 열면 -1 */
static int load_commands(const char *path)
{
    FILE *fp = fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;

    if (!fp)
        return -1;
    free_commands();
    while (n_cmds < CMD_DICT_MAX && getline(&line, &cap, fp) != -1) {
        line[strcspn(line, "\t\r\n")] = '\0';
        if (line[0] == '\0' || line[0] == '#')
            continue;
        char *name = strdup(line);
        if (!name)
            break;
        cmd_names[n_cmds++] = name;
    }
    free(line);
    fclose(fp);
    return n_cmds;
}

/* 사전 파일 name을 찾아 load로 읽는다. 셸을 어느 폴더에서 실행해도 찾을 수 있어야 한다.
 *   1. $SAFESH_DATA/<name>
 *   2. 실행 파일 옆의 data/<name> (/proc/self/exe로 실행 파일 위치를 안다)
 *   3. 현재 폴더의 data/<name>
 * 반환: load의 반환값(읽은 항목 수), 셋 다 못 열면 -1 */
static int load_data(const char *name, int (*load)(const char *path))
{
    char path[PATH_MAX + 64], exe[PATH_MAX];
    const char *env = getenv("SAFESH_DATA");
    ssize_t n;
    int r;

    if (env) {
        snprintf(path, sizeof path, "%s/%s", env, name);
        if ((r = load(path)) >= 0)
            return r;
    }
    n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        exe[n] = '\0';
        char *slash = strrchr(exe, '/');
        if (slash) {
            *slash = '\0';
            snprintf(path, sizeof path, "%s/data/%s", exe, name);
            if ((r = load(path)) >= 0)
                return r;
        }
    }
    snprintf(path, sizeof path, "data/%s", name);
    return load(path);
}

static void load_dicts(void)
{
    if (load_data("errors.tsv", err_load) < 0)
        fprintf(stderr, "safesh: 에러 사전(data/errors.tsv)을 못 찾아서 에러 설명 없이 시작해요\n");
    if (load_data("commands.tsv", load_commands) < 0)
        fprintf(stderr,
                "safesh: 명령어 사전(data/commands.tsv)을 못 찾아서 철자 제안 없이 시작해요\n");
}

/* ---------------------------------------------------------------------------
 * 화면
 * ------------------------------------------------------------------------- */

/* 프롬프트 위 상태 줄:  ~/project | 되돌리기 3개 | F2 타임라인 */
static void print_status_line(void)
{
    static struct timeline_entry list[TL_MAX]; /* static: 스택에 180KB를 올리지 않는다 */
    char cwd[PATH_MAX];
    const char *home = getenv("HOME");
    const char *shown = cwd;
    int n;

    if (!getcwd(cwd, sizeof cwd))
        snprintf(cwd, sizeof cwd, "?");
    if (home && home[0] && strncmp(cwd, home, strlen(home)) == 0 &&
        (cwd[strlen(home)] == '/' || cwd[strlen(home)] == '\0')) {
        static char tilde[PATH_MAX + 1];
        snprintf(tilde, sizeof tilde, "~%s", cwd + strlen(home));
        shown = tilde;
    }
    n = timeline_load(list, TL_MAX);
    if (n < 0)
        n = 0;
    /* 대화형일 때만 불리므로 stdout은 터미널이다. 흐린 글씨로 */
    printf("\033[2m %s | 되돌리기 %d%s개 | F2 타임라인\033[0m\n", shown, n, n >= TL_MAX ? "+" : "");
    fflush(stdout);
}

/* 되돌릴 수 없는 명령 앞에서 묻는다. Enter면 1(실행), 그 밖의 키면 0(취소).
 * 터미널이 아니면(스크립트로 입력을 흘려 넣을 때) 묻지 않고 실행한다. */
static int confirm_enter(void)
{
    if (ui_confirm("  실행하려면 Enter, 취소하려면 다른 키를 누르세요."))
        return 1;
    fprintf(stderr, "취소했어요.\n");
    return 0;
}

/* ---------------------------------------------------------------------------
 * 한 줄 처리
 * ------------------------------------------------------------------------- */

/* 화면을 직접 그리는 프로그램(vim, top...)이 하나라도 있으면 stderr를 가로채지 않는다 */
static int should_capture(const Pipeline *pl)
{
    for (int i = 0; i < pl->n; i++)
        if (pl->cmds[i].argv[0] && !err_should_capture(pl->cmds[i].argv[0]))
            return 0;
    return 1;
}

/* 실패한 명령에 한국어 설명을 붙인다 (F6) */
static void explain_failure(const Pipeline *pl, int status, const char *errbuf)
{
    char out[512], needle[MAX_LINE + 32];

    if (status == 0 || status > 128) /* 성공, 또는 Ctrl+C 같은 시그널 종료는 설명하지 않는다 */
        return;

    /* 명령을 못 찾은 경우: exec.c가 "safesh: <이름>: 명령을 찾을 수 없어요"를 찍는다 */
    if (status == 127) {
        for (int i = 0; i < pl->n; i++) {
            const char *name = pl->cmds[i].argv[0];
            if (!name)
                continue;
            snprintf(needle, sizeof needle, "safesh: %s: 명령을 찾을 수 없어요", name);
            if (!strstr(errbuf, needle))
                continue;
            if (err_suggest(name, cmd_names, n_cmds, out, sizeof out))
                ui_msg(UI_TIP, "💡 혹시 '%s' 명령을 치려고 했나요?", out);
            return;
        }
    }

    ui_explain(errbuf, status);
}

/* "격리 <명령>"을 처리한다 (2차 확장). pl은 "격리"를 뗀 뒤다.
 * 실행 중에는 진짜 폴더가 안 바뀌므로 실행 전 영향 분석·백업(3, 4단계)은 하지 않는다.
 * 끝난 뒤 isolate_finish가 실제로 바뀐 목록을 보고, 반영할 때 그 목록으로 백업한다. */
static int run_isolated(const char *line, const Pipeline *pl, int *status)
{
    char errbuf[ERRBUF_SIZE];
    struct launch_opts opts = {0, 1};

    if (pl->cmds[0].argv[0] == NULL) {
        fprintf(stderr, "safesh: 격리할 명령을 같이 적어 주세요. 예: 격리 make clean\n");
        *status = 2;
        return 0;
    }
    if (pl->n > 1) {
        fprintf(stderr, "safesh: 격리는 아직 파이프(|) 없이 명령 하나만 돼요\n");
        *status = 2;
        return 0;
    }
    if (isolate_begin() < 0) {
        *status = 1;
        return 0;
    }

    opts.capture_stderr = should_capture(pl);
    *status = exec_pipeline(pl, &opts, errbuf, sizeof errbuf);
    if (opts.capture_stderr)
        explain_failure(pl, *status, errbuf);

    isolate_finish(line);
    return 0;
}

/* line 한 줄을 처리한다. 반환: 0 계속, 1 셸 종료. *status는 마지막 종료 코드 */
static int run_line(const char *line, int *status)
{
    static Pipeline pl;   /* 약 10KB. 스택 대신 static */
    static UndoPlan plan; /* 약 64KB */
    char errbuf[ERRBUF_SIZE];
    struct launch_opts opts = {0, 0};
    int r, id = 0;

    /* 1. 파싱 */
    r = parse_line(line, &pl);
    if (r == PARSE_EMPTY)
        return 0;
    if (r == PARSE_ERR) {
        fprintf(stderr, "safesh: %s\n", parse_errmsg());
        *status = 2;
        return 0;
    }

    /* 1-1. 격리: 첫 단어가 "격리"면 떼어 내고 따로 처리한다 */
    if (isolate_strip(&pl))
        return run_isolated(line, &pl, status);

    /* 2. 내장 명령 */
    r = run_builtin(&pl, status);
    if (r == BUILTIN_EXIT)
        return 1;
    if (r == BUILTIN_DONE)
        return 0;

    /* 3. 영향 분석: 무엇이 바뀌는가 */
    r = undo_plan(&pl, &plan);
    if (r < 0 || plan.unsupported) {
        if (r < 0)
            ui_msg(UI_TIP, "⚠ 바뀌는 파일이 %d개를 넘어서 되돌리기를 준비할 수 없어요.",
                   UNDO_MAX_CHANGES);
        else
            ui_msg(UI_TIP, "⚠ 이 명령은 셸이 해석할 수 없어서 되돌릴 수 없어요.");
        if (!confirm_enter()) {
            *status = 1;
            return 0;
        }
    }

    /* 4. 백업: 실패하면 실행하지 않는다 (지킬 수 없는 변경은 만들지 않는다) */
    if (r == 0 && plan.n > 0) {
        id = undo_backup(&plan, line);
        if (id < 0) {
            *status = 1;
            return 0;
        }
    }

    /* 5. 실행 */
    opts.capture_stderr = should_capture(&pl);
    *status = exec_pipeline(&pl, &opts, errbuf, sizeof errbuf);

    /* 6. 결과 */
    if (id > 0)
        ui_msg(UI_DIM, "  (백업함: 변경 #%d · '되돌리기'로 복구)", id);
    if (opts.capture_stderr)
        explain_failure(&pl, *status, errbuf);
    return 0;
}

/* ---------------------------------------------------------------------------
 * 메인 루프
 * ------------------------------------------------------------------------- */

int main(void)
{
    char line[MAX_LINE];
    int status = 0;
    int interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);

    setlocale(LC_ALL, ""); /* 한글 폭 계산(wcwidth), 에러 메시지 */
    shell_init_signals();
    load_dicts();

    for (;;) {
        if (interactive) {
            print_status_line();
            int n = read_line("safesh> ", line, sizeof line);
            if (n == LINE_EOF)
                break;
            if (n == LINE_INTR)
                continue;
            if (n == LINE_TIMELINE) {
                status = timeline_run();
                continue;
            }
        } else {
            /* 파이프나 파일로 명령을 흘려 넣은 경우: 한 줄씩 읽는다 (자동 테스트용) */
            if (!fgets(line, sizeof line, stdin))
                break;
            line[strcspn(line, "\n")] = '\0';
        }

        if (run_line(line, &status))
            break;
    }

    if (interactive)
        fprintf(stderr, "👋 안녕히 가세요\n");
    err_free();
    free_commands();
    return status;
}
