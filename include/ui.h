/*
 * ui.h — 셸이 사용자에게 보여 주는 안내 문구 (A, src/ui.c)
 *
 * 안내는 모두 stderr로 낸다 (명령 출력인 stdout과 섞이지 않게).
 * 색은 stderr가 터미널일 때만 넣는다. 파일이나 파이프로 나갈 때 \033[... 찌꺼기가 남지 않게.
 */
#ifndef UI_H
#define UI_H

enum ui_tone {
    UI_DIM, /* 흐린 글씨: 부가 정보 (백업 번호 등) */
    UI_TIP  /* 노란 글씨: 에러 설명, 경고 */
};

/* printf처럼 쓰고, 끝에 줄바꿈을 붙인다 */
void ui_msg(enum ui_tone tone, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* errtext(에러 메시지)를 에러 사전에서 찾아 "💡 쉽게 말하면: ..." 한 줄을 띄운다.
 * 반환: 1 띄움, 0 사전에 없음 */
int ui_explain(const char *errtext, int status);

/* prompt를 띄우고 키 하나를 받는다. Enter면 1, 그 밖의 키면 0.
 * 터미널이 아니면(스크립트로 입력을 흘려 넣을 때) 묻지 않고 1 */
int ui_confirm(const char *prompt);

#endif /* UI_H */
