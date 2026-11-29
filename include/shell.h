/* shell.h — 팀 공용 헤더
 *
 * 각자 코드에서 공통 구조체나 상수가 필요하면 #include "shell.h" 로 가져온다.
 * 다른 모듈의 함수나 공통 변수가 필요하면 각자 pull 받은 뒤 여기에 추가해서 올린다.
 * 공용 파일이라 고칠 때는 카톡으로 알리고 PR로 바꾼다.
 */
#ifndef SHELL_H
#define SHELL_H

#include <stddef.h>

/* ---------------------------------------------------------------------------
 * 공통 상수
 * ------------------------------------------------------------------------- */
#define MAX_LINE 1024 /* 입력 한 줄 최대 바이트 수 ('\0' 포함) */
#define MAX_ARGS 64   /* 명령 하나의 argv 최대 개수 (끝의 NULL 포함) */
#define MAX_CMDS 16   /* 파이프로 이을 수 있는 최대 명령 수 */

/* ---------------------------------------------------------------------------
 * 파서(A)가 채우고 실행기(B)와 되돌리기(F5)가 읽는 구조체
 * ------------------------------------------------------------------------- */

/* 명령 하나. 예: grep -n main < a.c > out.txt */
typedef struct {
    char *argv[MAX_ARGS]; /* execvp 형식. {"grep", "-n", "main", NULL} + argv[0]이 cmd */
    char *in;             /* "< 파일"의 파일 이름. 없으면 NULL */
    char *out;            /* "> 파일" 또는 ">> 파일"의 파일 이름. 없으면 NULL */
    int append;           /* ">>"면 1, ">"면 0 */
} Cmd;

/* 한 줄 전체. 예: ls -l | grep c | wc -l  →  n = 3 */
typedef struct {
    Cmd cmds[MAX_CMDS];
    int n;                  /* 명령 개수. parse_line이 PARSE_OK를 돌려주면 1 이상 */
    char buf[MAX_LINE * 2]; /* 문자열의 실제 저장소. 위의 모든 char* 는 여기를 가리킨다 */
} Pipeline;

/* ---------------------------------------------------------------------------
 * 파서 (A, src/parse.c)
 * ------------------------------------------------------------------------- */
enum parse_result {
    PARSE_OK = 0,    /* 명령이 1개 이상 들어 있다. pl->n >= 1 */
    PARSE_EMPTY = 1, /* 빈 줄이거나 공백뿐이다. 아무것도 실행하지 않는다 */
    PARSE_ERR = -1   /* 문법 오류. 이유는 parse_errmsg()로 얻는다 */
};

/* line 한 줄을 pl에 채운다. line은 '\n' 없는 문자열 (read_line이 준 그대로).
 * - 토큰: 단어, |, <, >, >>  (기호는 공백 없이 붙어 있어도 따로 뗀다: ls>out)
 * - 따옴표 '...' "..." 안의 공백과 기호는 글자 그대로, \x 는 x 한 글자
 * - 따옴표 없는 단어의 *, ?, [ ], ~ 는 파일 이름으로 펼친다 (맞는 게 없으면 그대로)
 * - 지원하지 않는 것: ; & && $변수  → ;와 &는 PARSE_ERR (실수로 rm 인자가 되는 것 방지)
 * pl 안의 모든 문자열은 pl->buf를 가리킨다. malloc한 것은 없으니 free할 필요 없다. */
int parse_line(const char *line, Pipeline *pl);

/* 마지막 parse_line이 PARSE_ERR일 때의 이유 (한국어 한 줄). 그 외에는 "" */
const char *parse_errmsg(void);

/* ---------------------------------------------------------------------------
 * 실행기 + Ctrl+C 처리 (B, src/exec.c)
 * ------------------------------------------------------------------------- */
struct launch_opts {
    int capture_stderr; /* 1이면 stderr를 화면에 그대로 내보내면서 끝부분을 errbuf에 보관 (F6용) */
    int isolate; /* 1이면 자식이 exec 전에 isolate_enter()로 필름 위에 올라간다 (isolate.h) */
};

/* 파이프라인을 실행하고 끝날 때까지 기다린다.
 * 반환: 마지막 명령의 종료 코드
 *   0~255 정상 종료 / 127 명령 없음 / 126 실행 권한 없음 / 128+N 시그널 N으로 죽음 / 1 셸 내부 실패
 * errbuf: capture_stderr가 1일 때 stderr 마지막 (errcap-1)바이트. 항상 '\0'으로 끝난다.
 * o, errbuf는 NULL이어도 된다. */
int exec_pipeline(const Pipeline *pl, const struct launch_opts *o, char *errbuf, size_t errcap);

/* F2: main()이 시작할 때 한 번 부른다.
 * 이걸 부른 뒤부터 Ctrl+C, Ctrl+\, Ctrl+Z에 셸은 죽거나 멈추지 않고,
 * exec_pipeline은 명령을 새 프로세스 그룹에서 실행해 Ctrl+C가 명령에게만 가게 한다. */
void shell_init_signals(void);

#endif /* SHELL_H */
