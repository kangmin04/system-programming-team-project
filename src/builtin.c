/*
 * builtin.c — 내장 명령 (F1)                                        담당: 김강민 (A)
 *
 * cd가 내장 명령이어야 하는 이유:
 *   현재 폴더는 프로세스마다 따로 있다. 자식이 chdir 해도 자식만 바뀌고 끝나면 사라진다.
 *   그래서 셸 프로세스가 직접 chdir 해야 다음 명령부터 새 폴더에서 돈다.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "builtin.h"
#include "timeline.h"
#include "ui.h"
#include "undo.h"

static int do_cd(char *const argv[])
{
    const char *dir = argv[1];
    char msg[1024], old[4096];

    if (argv[1] && argv[2]) {
        fprintf(stderr, "safesh: cd: 폴더는 하나만 줄 수 있어요\n");
        return 1;
    }
    if (!dir) {
        dir = getenv("HOME");
        if (!dir) {
            fprintf(stderr, "safesh: cd: HOME이 비어 있어서 갈 곳을 모르겠어요\n");
            return 1;
        }
    } else if (strcmp(dir, "-") == 0) {
        dir = getenv("OLDPWD");
        if (!dir) {
            fprintf(stderr, "safesh: cd: 직전 폴더가 없어요\n");
            return 1;
        }
        printf("%s\n", dir);
    }

    if (!getcwd(old, sizeof old))
        old[0] = '\0';
    if (chdir(dir) < 0) {
        snprintf(msg, sizeof msg, "safesh: cd: %s: %s", dir, strerror(errno));
        fprintf(stderr, "%s\n", msg);
        ui_explain(msg, 1); /* cd 실패에도 F6처럼 설명을 붙인다 */
        return 1;
    }
    if (old[0])
        setenv("OLDPWD", old, 1);
    if (getcwd(old, sizeof old))
        setenv("PWD", old, 1);
    return 0;
}

static int do_exit(char *const argv[], int last_status)
{
    char *end;
    long code;

    if (!argv[1])
        return last_status;
    code = strtol(argv[1], &end, 10);
    if (*end != '\0') {
        fprintf(stderr, "safesh: exit: 숫자가 아니에요: %s\n", argv[1]);
        return 2;
    }
    return (int)(code & 0xff);
}

static int do_undo(void)
{
    int id = undo_last();

    if (id < 0)
        return 1; /* 원인은 undo_last가 stderr에 찍었다 */
    if (id == 0) {
        fprintf(stderr, "되돌릴 변경이 없어요.\n");
        return 0;
    }
    fprintf(stderr, "↩ 되돌렸어요 (변경 #%d)\n", id);
    return 0;
}

static int is_builtin_name(const char *s)
{
    static const char *const names[] = {"cd", "exit", "되돌리기", "undo", "타임라인", "timeline"};

    if (!s)
        return 0;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (strcmp(s, names[i]) == 0)
            return 1;
    return 0;
}

int run_builtin(const Pipeline *pl, int *status)
{
    const Cmd *c = &pl->cmds[0];
    const char *name = c->argv[0];

    /* 파이프 어디에든 내장 명령이 끼어 있으면 막는다. (ls | cd 같은 건 의미가 없다) */
    for (int i = 0; i < pl->n; i++) {
        if (is_builtin_name(pl->cmds[i].argv[0]) &&
            (pl->n > 1 || pl->cmds[i].in || pl->cmds[i].out)) {
            fprintf(stderr, "safesh: %s 명령은 파이프나 < > 와 같이 쓸 수 없어요\n",
                    pl->cmds[i].argv[0]);
            *status = 2;
            return BUILTIN_DONE;
        }
    }
    if (!is_builtin_name(name))
        return BUILTIN_NO;

    if (strcmp(name, "cd") == 0) {
        *status = do_cd(c->argv);
    } else if (strcmp(name, "exit") == 0) {
        *status = do_exit(c->argv, *status);
        return BUILTIN_EXIT;
    } else if (strcmp(name, "되돌리기") == 0 || strcmp(name, "undo") == 0) {
        *status = do_undo();
    } else {
        *status = timeline_run();
    }
    return BUILTIN_DONE;
}
