/*
 * isolate.h — 격리 실행 (2차 확장, src/isolate.c)
 *
 *   safesh> 격리 make clean
 *
 * 명령 하나를 "투명 필름"(overlayfs) 위에서 실행한다. 명령이 현재 폴더에 하는 변경은
 * 전부 필름(위층)에만 쌓이고 진짜 폴더는 그대로다. 끝나면 바뀐 목록을 보여 주고 고르게 한다.
 *
 * 부르는 순서
 *   셸(부모)  isolate_strip → isolate_begin → exec_pipeline(isolate=1) → isolate_finish
 *   자식                                    └ fork 뒤 exec 전에 isolate_enter
 *
 * 임시 층 위치: $SAFESH_ISO_DIR, 없으면 /var/tmp/safesh-<uid>
 *   iso-XXXXXX/upper/  변경이 쌓이는 위층
 *   iso-XXXXXX/work/   overlayfs가 내부 작업용으로 쓰는 빈 폴더
 *   ~/.safesh에 두지 않는 이유: 홈에서 격리하면 위층이 아래층(현재 폴더) 안에 들어가서
 *   overlayfs가 마운트를 거부한다.
 */
#ifndef ISOLATE_H
#define ISOLATE_H

#include "shell.h"

/* 첫 단어가 "격리"면 떼어 내고 1, 아니면 그대로 두고 0 */
int isolate_strip(Pipeline *pl);

/* 셸 쪽. 현재 폴더를 기억하고 임시 층 폴더를 만든다. 반환: 0 성공, -1 실패(이유는 stderr) */
int isolate_begin(void);

/* 자식 쪽. fork 뒤 exec 전에 부른다. 이 프로세스만 필름 위에 올린다.
 * 반환: 0 성공, -1 실패(이유는 stderr. 부른 쪽은 _exit(126)) */
int isolate_enter(void);

/* 셸 쪽. 명령이 끝난 뒤 부른다. line은 원래 명령줄 (저널에 남는다)
 *   위층을 훑어 바뀐 목록을 보여 주고 묻는다. Enter → 반영, 다른 키 → 버림
 *   반영은 undo_backup으로 백업한 뒤 하므로 '되돌리기'로 되돌릴 수 있다
 *   터미널이 아니면(스크립트) 묻지 않고 반영한다 (ui_confirm)
 *   끝나면 임시 층을 지운다. 반영이 중간에 실패하면 살펴볼 수 있게 남긴다
 * 반환: 변경 번호(1 이상), 0(바뀐 것 없음, 버림, 되돌리기 없이 반영), -1(실패. 이유는 stderr) */
int isolate_finish(const char *line);

#endif /* ISOLATE_H */
