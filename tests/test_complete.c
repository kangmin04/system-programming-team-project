#include "lineedit.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void)
{
    char c[128][256];
    int n = complete_candidates("pw", 1, c, 128);
    int found = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(c[i], "pwd"))
            found = 1;
    assert(found);

    /* 공통 앞부분: notes1, notes2 → "notes" (5바이트). bash의 no<Tab> → notes */
    char p[3][256] = {"notes1", "notes2", "notes/"};
    assert(complete_common_prefix(p, 2) == 5);
    assert(complete_common_prefix(p, 3) == 5);
    assert(complete_common_prefix(p, 1) == 6); /* 후보 1개면 이름 전체 */
    assert(complete_common_prefix(p, 0) == 0);
    /* 가나 / 가다: "가" 다음 글자의 첫 바이트(0xEB)가 같아도 글자 중간에서 끊지 않는다 */
    char k[2][256] = {"가나", "가다"};
    assert(complete_common_prefix(k, 2) == strlen("가"));
    assert(!strcmp(line_hint("cd"), "폴더 이동"));
    assert(!strcmp(line_hint("sleep"), "정해진 시간 동안 기다리기"));

    /* 옵션·서브커맨드 해설 */
    assert(!strcmp(line_hint_full("ls"), "파일 목록 보기"));
    assert(!strcmp(line_hint_full("ls -la"), "파일 목록 보기 · -l 자세히 · -a 숨김 파일까지"));
    assert(!strcmp(line_hint_full("  ls -l -a docs"),
                   "파일 목록 보기 · -l 자세히 · -a 숨김 파일까지"));
    assert(!strcmp(line_hint_full("ls -ll"), "파일 목록 보기 · -l 자세히")); /* 겹치면 한 번만 */
    assert(!strcmp(line_hint_full("ls --all"), "파일 목록 보기 · --all 숨김 파일까지"));
    assert(!strcmp(line_hint_full("ls --color=auto"), "파일 목록 보기")); /* 표에 없는 옵션 */
    assert(!strcmp(line_hint_full("rm -rf build"),
                   "⚠️ 파일 삭제 (되돌리기 확인) · -r 폴더째 삭제 · -f 묻지 않고 삭제"));
    assert(!strcmp(line_hint_full("git status"), "버전 관리 · status 바뀐 파일 상태 보기"));
    assert(!strcmp(line_hint_full("git add status"), "버전 관리 · add 커밋할 파일 담기"));
    assert(!strcmp(line_hint_full("tar -xzf a.tgz"),
                   "파일 묶기, 풀기 · -x 풀기 · -z gzip 압축 · -f 묶음 파일 이름 지정"));
    assert(!strcmp(line_hint_full("tar xzf a.tgz"),
                   "파일 묶기, 풀기 · -x 풀기 · -z gzip 압축 · -f 묶음 파일 이름 지정"));
    assert(!strcmp(line_hint_full("find . -name x"), "파일 검색 · -name 이름으로")); /* 안 나뉨 */
    assert(!strcmp(line_hint_full("kill -9 123"), "⚠️ 프로그램에 종료 신호 보내기 · -9 강제 종료"));
    assert(!strcmp(line_hint_full("chmod +x run.sh"), "권한 바꾸기 · +x 실행 권한 주기"));
    assert(!strcmp(line_hint_full("cd -"), "폴더 이동 · - 방금 있던 폴더로"));
    assert(!strcmp(line_hint_full("ls -l | sort -r"), "파일 목록 보기 · -l 자세히")); /* | 앞만 */

    /* '-'까지만 치면 쓸 수 있는 옵션 이름 나열 */
    assert(!strcmp(line_hint_full("ls -"), "파일 목록 보기 · 옵션: -l -a --all -h -R -t -S -r"));
    assert(!strcmp(line_hint_full("ls - "), "파일 목록 보기")); /* 다 친 단어 */
    assert(!strcmp(line_hint_full("ls -l -"),
                   "파일 목록 보기 · -l 자세히 · 옵션: -a --all -h -R -t -S -r")); /* 친 건 뺌 */
    assert(!strcmp(line_hint_full("git -"), "버전 관리 · 옵션: -m -b --oneline -f --force --hard"));
    assert(!strcmp(line_hint_full("cd -"), "폴더 이동 · - 방금 있던 폴더로")); /* '-' 자체가 옵션 */
    assert(!strcmp(line_hint_full("pwd -"), "현재 경로 보기"));       /* 옵션 표에 없음 */
    assert(!strcmp(line_hint_full("ls | sort -"), "파일 목록 보기")); /* 파이프 뒤는 안 봄 */
    assert(line_hint_full("") == NULL);
    assert(line_hint_full("없는명령 -l") == NULL);
    puts("completion tests PASS");
    return 0;
}
