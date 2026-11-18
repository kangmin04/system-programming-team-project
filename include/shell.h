/* shell.h — 팀 공용 헤더 (모듈 사이 인터페이스)
 *
 * 모든 .c 파일은 이 헤더 하나만 include 해서 서로의 함수를 부른다.
 * 공용 파일이라 고칠 때는 카톡으로 알리고 PR로 바꾼다. (docs/contract.md)
 *
 * 팀 공통 규칙 (contract.md 요약)
 *   1. 메모리   : Pipeline 안의 문자열은 파서가 관리한다. 실행기는 malloc/free를 쓰지 않는다.
 *   2. 입력     : input_readline이 준 문자열에는 \n이 없고, 돌아올 때 터미널은 원래 모드다.
 *   3. 종료 코드: 정상 0~255, 시그널 종료 128+번호(Ctrl+C는 130), 명령 없음 127, 셸 내부 실패 1.
 *   4. 시그널   : signal, sigaction은 exec.c에서만 부른다.
 *   5. fd       : 셸 프로세스의 0, 1, 2번은 바꾸지 않는다. 연 fd는 연 사람이 닫는다.
 *   6. 메시지   : 셸이 직접 내는 안내와 에러는 stderr로 출력한다.
 */
#ifndef SHELL_H
#define SHELL_H

#include <stddef.h>

#define MAX_CMDS 16   /* 파이프로 이을 수 있는 최대 명령 수 */

/* ---------------------------------------------------------------------------
 * 입력기 (박현준)
 * ------------------------------------------------------------------------- */
char *input_readline(const char *prompt);          /* Ctrl+D면 NULL */

/* ---------------------------------------------------------------------------
 * 파서 (유다경)
 * ------------------------------------------------------------------------- */
struct cmd {
    char **argv;     /* NULL로 끝나는 인자 배열. argv[0]이 명령 이름 */
    char  *in;       /* "< 파일"의 파일 이름, 없으면 NULL */
    char  *out;      /* "> 파일" 또는 ">> 파일"의 파일 이름, 없으면 NULL */
    int    append;   /* ">>"면 1, ">"면 0 */
};
struct pipeline {
    struct cmd *cmds;   /* 파이프(|)로 이어진 명령들 */
    int         n;      /* 명령 개수 (MAX_CMDS 이하) */
};
int parse_line(const char *line, struct pipeline *pl);

/* ---------------------------------------------------------------------------
 * 영향 분석 (김강민)
 * ------------------------------------------------------------------------- */
enum change_kind { CH_DEL, CH_MOVE, CH_NEW, CH_MOD };
struct change { enum change_kind kind; char *path, *dest; };
struct plan   { struct change *items; int n; int unsupported; };
int undo_plan(const struct pipeline *pl, struct plan *out);

/* ---------------------------------------------------------------------------
 * 백업과 복구 (김강민)
 * ------------------------------------------------------------------------- */
struct undo_entry;   /* 내용은 타임라인 담당과 저널 형식을 정한 뒤 채운다 */
int  undo_backup(const struct plan *p, const char *line);   /* 변경 번호, 실패면 음수 */
void undo_commit(int id, int exit_status);
int  undo_last(void);
int  undo_to(int id);
int  undo_list(struct undo_entry *buf, int max);             /* 타임라인 화면용 */

/* ---------------------------------------------------------------------------
 * 실행기 + Ctrl+C 처리 (정한희, src/exec.c)
 * ------------------------------------------------------------------------- */
struct launch_opts {
    int capture_stderr;   /* 1이면 stderr를 화면에 그대로 내보내면서 끝부분을 errbuf에 보관 (F6용) */
    int isolate;          /* 격리 실행 (2차 확장, 지금은 훅 자리만 있음) */
};

/* 파이프라인을 실행하고 끝날 때까지 기다린다.
 * 반환: 마지막 명령의 종료 코드 (규칙 3)
 *   0~255 정상 종료 / 127 명령 없음 / 126 실행 권한 없음 / 128+N 시그널 N으로 죽음 / 1 셸 내부 실패
 * errbuf: capture_stderr가 1일 때 stderr 마지막 (errcap-1)바이트. 항상 '\0'으로 끝난다.
 * o, errbuf는 NULL이어도 된다. */
int exec_pipeline(const struct pipeline *pl, const struct launch_opts *o,
                  char *errbuf, size_t errcap);

/* F2: main()이 시작할 때 한 번 부른다.
 * 이걸 부른 뒤부터 Ctrl+C, Ctrl+\, Ctrl+Z에 셸은 죽거나 멈추지 않고,
 * exec_pipeline은 명령을 새 프로세스 그룹에서 실행해 Ctrl+C가 명령에게만 가게 한다. */
void shell_init_signals(void);

/* ---------------------------------------------------------------------------
 * 에러 번역과 사전 (김강민)
 * ------------------------------------------------------------------------- */
int err_explain(const char *errbuf, int status, char *out, size_t cap);
const char *hint_for(const char *cmd);

#endif /* SHELL_H */
