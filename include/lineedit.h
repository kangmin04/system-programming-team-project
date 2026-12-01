#ifndef LINEEDIT_H
#define LINEEDIT_H
#include <stddef.h>

/* read_line 반환값 (0 이상이면 읽은 줄의 바이트 수) */
enum {
    LINE_EOF = -1,  /* 빈 줄에서 Ctrl+D */
    LINE_INTR = -2, /* Ctrl+C로 입력 취소 */
    LINE_TIMELINE = -3 /* F2(또는 F7): 변경 타임라인을 열어 달라는 요청. out은 빈 문자열 */
};

/* Return: >=0 byte length; LINE_EOF, LINE_INTR, LINE_TIMELINE (see above). */
int read_line(const char *prompt, char *out, size_t cap);
/* Returns candidate count; copies up to max candidates into out. */
int complete_candidates(const char *prefix, int command_position, char out[][256], int max);
/* 후보 n개가 모두 똑같이 시작하는 앞부분의 바이트 수. 예: notes1, notes2 → 5 ("notes").
 * UTF-8 글자 중간에서 끊지 않는다. n이 0 이하면 0. */
size_t complete_common_prefix(char cand[][256], int n);
const char *line_hint(const char *command);
/* 줄 전체를 보고 명령 설명 + 옵션·서브커맨드 해설을 만든다. 예: "ls -la" →
 * "파일 목록 보기 · -l 자세히 · -a 숨김 파일까지". 모르는 명령이면 NULL. */
const char *line_hint_full(const char *line);
#endif
