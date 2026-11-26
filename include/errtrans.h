/*
 * errtrans.h — 에러 번역 
 *
 * 여기 함수들은 전부 "문자열 → 문자열" 순수 함수라 셸 없이 테스트할 수 있다.
 *
 * 구현 순서 (errtrans.c 안의 ①~⑤ 표시와 같다)
 *   ① err_load / err_free      data/errors.tsv 읽기
 *   ② err_explain              stderr 내용과 사전 대조 → 설명
 *   ③ err_keep_tail            stderr 마지막 4KB만 보관
 *   ④ err_should_capture       vim, top 같은 화면 프로그램은 가로채지 않기
 *   ⑤ err_suggest              없는 명령이면 철자가 비슷한 명령 제안
 *   ⑥ exec.c 연결              B와 상의 (pipe + tee)
 */
#ifndef ERRTRANS_H
#define ERRTRANS_H

#include <stddef.h>

#define ERR_TAIL_MAX 4096 /* stderr를 보관하는 최대 바이트 수 */

/*
 * ① 에러 사전 파일(한 줄에 "패턴\t설명")을 읽어 메모리에 올린다.
 * - '#'로 시작하는 줄과 빈 줄은 건너뛴다.
 * - 다시 부르면 이전 사전을 버리고 새로 읽는다.
 * - 반환: 읽은 항목 수, 파일을 못 열면 -1
 */
int err_load(const char *path);

/* ① 사전 메모리를 해제한다. 셸 종료 전에 한 번 부른다. */
void err_free(void);

/*
 * ② errbuf(가로챈 stderr)에서 사전 패턴을 찾아 out에 한국어 설명을 쓴다.
 * - status: 명령의 종료 코드. 0이면 번역하지 않는다.
 * - 패턴이 여러 개 걸리면 errbuf에서 가장 뒤에 나온 것을 쓴다(마지막 에러가 원인일 때가 많다).
 * - 반환: 1(설명을 씀), 0(해당 없음, out은 빈 문자열)
 */
int err_explain(const char *errbuf, int status, char *out, size_t cap);

/*
 * ③ buf(현재 길이 *len, 용량 cap)에 data n바이트를 덧붙인다.
 *    넘치면 앞부분을 버려 항상 "마지막 cap-1 바이트"만 남긴다. buf는 항상 '\0'으로 끝난다.
 */
void err_keep_tail(char *buf, size_t cap, size_t *len, const char *data, size_t n);

/* ④ argv0가 vim, nano, top, less, man 처럼 화면을 직접 그리는 프로그램이면 0, 아니면 1 */
int err_should_capture(const char *argv0);

/*
 * ⑤ 없는 명령(typo)과 편집 거리가 2 이하인 후보 중 가장 가까운 것을 out에 쓴다.
 * - cands: 명령 이름 배열, n: 개수 (main.c가 data/commands.tsv에서 읽은 목록을 넘긴다)
 * - 반환: 1(제안 있음), 0(없음)
 */
int err_suggest(const char *typo, const char *const *cands, int n, char *out, size_t cap);

#endif /* ERRTRANS_H */
