/*
 * undo.h — F5 되돌리기 (D 담당)
 *
 * flow : parse_line → run_builtin → undo_plan → undo_backup → execute
 *   ① undo_plan   : Pipeline을 보고 "무엇이 바뀔지" 목록만 만듦. (파일은 안 건드림)
 *   ② undo_backup : 목록의 파일을 백업하고 저널에 적는다 (백업은 워커 스레드)
 *   ③ undo_last   : 아직 안 되돌린 마지막 변경을 원래대로 돌린다
 *
 * 저장 위치: $SAFESH_HOME (없으면 ~/.safesh)
 *   backup/<번호>/<순서>  백업 파일
 *   journal               변경 한 건당 한 줄, 탭으로 구분
 *     <번호> undo <종류> <순서> <시각> <원래경로> <목적지|-> <명령줄>
 *     <번호> undone <시각>          ← 되돌린 뒤 덧붙이는 줄
 */
#ifndef UNDO_H
#define UNDO_H

#include "shell.h"

#define UNDO_MAX_CHANGES 64 /* 한 줄에서 지킬 수 있는 최대 변경 수 */
#define UNDO_PATH 512       /* 경로 최대 길이 ('\0' 포함). 항상 절대 경로로 저장 */

enum {
    CH_DEL,  /* 지움       : rm                   → 하드링크 백업 */
    CH_MOVE, /* 옮김       : mv path → dest       → dest가 있었으면 하드링크 백업 */
    CH_NEW,  /* 새로 생김  : cp, >, >> (없던 파일) → 되돌릴 때 지운다 */
    CH_MOD   /* 내용 바뀜  : cp, >, >> (있던 파일) → 복사 백업 */
};

typedef struct {
    int kind;             /* CH_DEL, CH_MOVE, CH_NEW, CH_MOD */
    char path[UNDO_PATH]; /* 원래 경로 */
    char dest[UNDO_PATH]; /* CH_MOVE의 목적지. 나머지는 빈 문자열 */
} Change;

typedef struct {
    Change items[UNDO_MAX_CHANGES];
    int n;           /* 적은 개수 */
    int unsupported; /* 1이면 "되돌릴 수 없어요" 경고 후 Enter 확인 (호출한 쪽 몫) */
} UndoPlan;

/*
 * pl을 읽고 plan을 채움. 파일은 건드리지 않고 stat만. 
 * - 반환: 0 성공, -1 변경이 UNDO_MAX_CHANGES개를 넘음
 * - plan->n == 0이면 백업 없이 바로 실행
 */
int undo_plan(const Pipeline *pl, UndoPlan *plan);

/*
 * plan의 파일을 백업하고 저널에 적는다. line은 저널에 남길 원래 명령줄.
 * - 반환: 변경 번호(1 이상), 0(백업할 것 없음), -1(실패 → 명령을 실행하지 말 것)
 */
int undo_backup(const UndoPlan *plan, const char *line);

/*
 * 아직 안 되돌린 마지막 변경을 되돌림. 
 * - 반환: 되돌린 변경 번호, 0(되돌릴 것 없음), -1(실패. 원인은 stderr)
 */
int undo_last(void);

#endif /* UNDO_H */
