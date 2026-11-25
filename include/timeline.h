/*
 * timeline.h — F7 변경 타임라인 (담당: 유다경)
 *
 * 되돌리기(F5)가 남긴 저널을 읽어 "아직 되돌리지 않은 변경" 목록을 전체 화면으로 보여 주고,
 * 고른 변경까지 한 번에 되돌린다. 되돌리기는 undo.h의 undo_last()를 여러 번 불러서 한다.
 *
 * 메인 루프에서 쓰는 법: 사용자가 "타임라인"을 치거나 F2를 누르면 timeline_run()을 부른다.
 * 빌드: -lncursesw 필요
 */
#ifndef TIMELINE_H
#define TIMELINE_H

#include "shell.h"

#define TL_MAX 100      /* 화면에 보여 줄 최대 변경 수 (최근 것부터) */
#define TL_SHOW_PATHS 3 /* 변경 하나에서 보여 줄 파일 이름 수 */
#define TL_PATH 256     /* 보여 주기용 경로 길이. 길면 잘린다 */

/* 변경 한 건 = 명령 한 줄이 바꾼 파일들 (저널에서 번호가 같은 줄들) */
struct timeline_entry {
    int id;              /* 변경 번호 (저널의 번호) */
    long when;           /* 백업한 시각 (time_t) */
    int count;           /* 바뀐 파일 수 */
    int kinds[4];        /* 종류별 개수: 지움, 옮김, 새로 생김, 내용 바뀜 */
    char line[MAX_LINE]; /* 그때 친 명령줄 */
    char paths[TL_SHOW_PATHS][TL_PATH]; /* 바뀐 파일 앞의 몇 개 */
};

/* 저널을 읽어 아직 되돌리지 않은 변경을 최신순으로 out에 채운다.
 * 반환: 채운 개수 (0이면 되돌릴 것 없음), -1 저널 위치를 못 구함 */
int timeline_load(struct timeline_entry *out, int max);

/* 목록을 전체 화면으로 보여 주고 고르게 한다. 반환: 고른 칸 번호(0이 최신), 취소면 -1 */
int timeline_pick(const struct timeline_entry *e, int n);

/* 최신 변경부터 id까지 차례로 되돌린다. 반환: 되돌린 개수, 중간에 실패하면 -1 */
int timeline_undo_to(int id);

/* 위 셋을 이어 붙인 것. 메인 루프는 이것만 부르면 된다. 반환: 0 성공·취소, 1 실패 */
int timeline_run(void);

#endif /* TIMELINE_H */
