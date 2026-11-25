/*
 * builtin.h — 내장 명령 (A, src/builtin.c)
 *
 * 자식 프로세스에서 실행하면 효과가 없거나(cd), 셸 자신의 상태를 다루는 명령(exit, 되돌리기,
 * 타임라인)은 fork 하지 않고 셸 프로세스 안에서 직접 처리한다.
 *
 *   cd [폴더]            폴더 이동. 인자가 없으면 HOME, "-"면 직전 폴더
 *   exit [코드]          셸 종료
 *   되돌리기 | undo      마지막 변경 하나를 되돌린다 (undo_last)
 *   타임라인 | timeline  변경 타임라인 화면을 연다 (timeline_run). F2 키와 같다
 */
#ifndef BUILTIN_H
#define BUILTIN_H

#include "shell.h"

enum builtin_result {
    BUILTIN_NO = 0,   /* 내장 명령이 아니다. 실행기로 넘긴다 */
    BUILTIN_DONE = 1, /* 처리했다. *status에 종료 코드가 들어 있다 */
    BUILTIN_EXIT = 2  /* 셸을 끝내야 한다. *status에 종료 코드가 들어 있다 */
};

/* pl이 내장 명령이면 처리한다.
 * - 내장 명령은 파이프나 리다이렉션과 같이 쓸 수 없다. 섞여 있으면 안내하고 BUILTIN_DONE(*status=2)
 * - exit()를 직접 부르지 않는다. 종료 전 정리는 main이 한다. */
int run_builtin(const Pipeline *pl, int *status);

#endif /* BUILTIN_H */
