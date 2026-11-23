/*
 * errtrans.c — 에러 번역
 */
#define _GNU_SOURCE /* getline */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "errtrans.h"

#define ERR_MAX_ENTRIES 64

struct err_entry {
    char *pattern; /* 영어 에러 문구 일부. 예: "Permission denied" */
    char *desc;    /* 한국어 설명 */
};

static struct err_entry dict[ERR_MAX_ENTRIES];
static int n_dict;

/* ① 사전 읽기 */

int err_load(const char *path)
{
    FILE *fp = fopen(path, "r");
    char *line = NULL;
    size_t lcap = 0;

    if (fp == NULL)
        return -1;
    err_free();

    //getline : 줄 길이에 맞게 버퍼를 알아서 늘려주는 읽기함수
    while (getline(&line, &lcap, fp) != -1) {

        if (n_dict >= ERR_MAX_ENTRIES)
            break;

        line[strcspn(line, "\n")] = '\0';
        if (line[0] == '\0' || line[0] == '#')
            continue;

        char *tab = strchr(line, '\t');
        if (tab == NULL)
            continue;
        *tab = '\0'; // 탭 자리 기준으로 끊어버림. 탭 앞은 패턴, 탭 뒤(tab+1)는 설명
        if (line[0] == '\0')
            continue;

        // line버퍼는 다음 줄 읽을 때 덮어씌워지니, 내용을 새 메모리에 복사해서 보관한다. strdup = malloc(strlen + 1) + strcpy
        // 문자열을 따로 오래 보관하려면 strdup 사용.
        // 그냥 pattern = line으로 해줬다면, 모든 항목이 같은 버퍼를 가리키게됨
        //
        dict[n_dict].pattern = strdup(line);
        dict[n_dict].desc = strdup(tab + 1);
        if (dict[n_dict].pattern == NULL || dict[n_dict].desc == NULL) {
            free(dict[n_dict].pattern);
            free(dict[n_dict].desc);
            break; /* 메모리 부족. 지금까지 읽은 것만 쓴다 */
        }
        n_dict++;
    }
    free(line);
    fclose(fp);
    return n_dict;
}

void err_free(void)
{
    for (int i = 0; i < n_dict; i++) {
        free(dict[i].pattern);
        free(dict[i].desc);
        dict[i].pattern = NULL;
        dict[i].desc = NULL;
    }
    n_dict = 0;
}

/* ② 사전 대조 */

// hay에서 neelde 찾음. 마지막에 나온는거로 ...
// strstr은 "처음" 나오는 위치만 알려주니, 찾은 자리 한 칸 뒤부터 다시 찾는 걸 반복.
// 더 이상 안 나올 때 직전에 찾은 자리(last)가 마지막 위치
// 예: hay = "a: Permission denied\nb: Permission denied" → 두 번째 "Permission" 자리
static const char *last_strstr(const char *hay, const char *needle)
{
    const char *last = NULL;
    const char *p = hay;

    while ((p = strstr(p, needle)) != NULL) {
        last = p;
        p++; // p 그대로 다시 찾으면 같은 자리를 계속 찾아서 무한 반복. 한 칸 뒤부터 찾음
    }
    return last;
}

int err_explain(const char *errbuf, int status, char *out, size_t cap)
{
    const char *best_desc = NULL; // 지금까지 고른 설명
    const char *best_pos = NULL; // 그 설명의 패턴이 errbuf 어디에 있었는지 (뒤일수록 우선)

    if (cap > 0)
        out[0] = '\0'; // 아무것도 못 찾았을 때도 out이 빈 문자열이 되게 먼저 비움!
    if (status == 0 || errbuf == NULL)
        return 0; // 성공한 명령(0)은 stderr에 경고가 있어도 번역하지 않음

    for (int i = 0; i < n_dict; i++) {
        /* errbuf 안에서 dict[i].pattern이 "마지막으로" 나오는 위치 찾기 */
        const char *pos = last_strstr(errbuf, dict[i].pattern);

        /* 그 위치가 best_pos보다 뒤면 best_pos, best_desc 갱신 */
        // 포인터끼리 > 비교가 되는 이유: pos, best_pos 둘 다 같은 배열(errbuf) 안을 가리키니
        // 주소가 클수록 문자열에서 뒤쪽이다.
        // 왜 "뒤"를 고르나: 앞쪽 에러는 연쇄로 생긴 경우가 많고, 마지막 에러가 실제 원인일 때가 많음!!!
        // (사전 순서대로 첫 번째 걸린 걸 쓰면 errors.tsv 줄 순서에 따라 결과가 바뀌어 버린다)
        if (pos != NULL && (best_pos == NULL || pos > best_pos)) {
            best_pos = pos;
            best_desc = dict[i].desc;
        }
    }

    if (best_desc == NULL)
        return 0;
    /* snprintf(out, cap, "→ %s", best_desc) 같은 형식으로 쓰기 */
    // strcpy 대신 snprintf: out 크기(cap)를 넘지 않게 잘라 쓰고 항상 '\0'
    snprintf(out, cap, "→ %s", best_desc);
    return 1;
}

/* ③ 마지막 4KB 보관 */

void err_keep_tail(char *buf, size_t cap, size_t *len, const char *data, size_t n)
{

    // 왜 "끝"만 남기나: 에러 원인은 보통 출력의 마지막에 나옴
    // stderr가 수 MB여도 메모리는 cap(4KB)만 쓰고, 마지막 에러는 놓치지 않음
    if (cap == 0)
        return; // '\0' 자리조차 없으면 아무것도 못 한다 (아래 cap-1이 거대한 수가 되는 것도 막음)

    size_t room = cap - 1; // 실제 글자를 담을 수 있는 칸 수. 한 칸은 '\0' 몫으로 남긴다

    /* n >= cap-1 이면 data의 마지막 cap-1 바이트만 복사하고 끝 */
    // 새로 들어온 것만으로 꽉 차거나 넘치면, 기존 buf 내용은 어차피 다 밀려나니 볼 필요가 없다.
    // data + (n - room) = data에서 끝 room 바이트가 시작하는 자리
    if (n >= room) {
        memcpy(buf, data + (n - room), room);
        *len = room;
        buf[*len] = '\0';
        return;
    }

    /* *len + n > cap-1 이면 앞에서 넘치는 만큼 memmove로 밀어내기 */
    // drop = 넘치는 바이트 수. 기존 내용 앞에서 drop만큼 버리고 나머지를 맨 앞으로 당긴다.
    // memcpy가 아니라 memmove인 이유: 복사 원본(buf+drop)과 대상(buf)이 같은 배열이라 겹친다.
    // memcpy는 겹치는 복사 결과를 보장하지 않고, memmove는 겹쳐도 안전하게 옮겨준다.
    if (*len + n > room) {
        size_t drop = *len + n - room;
        memmove(buf, buf + drop, *len - drop);
        *len -= drop;
    }

    /* 뒤에 data memcpy, *len 갱신, buf[*len] = '\0' */
    // 여기선 data(파이프에서 읽은 임시 버퍼)와 buf가 다른 메모리라 겹치지 않으니 memcpy로 충분
    // data는 '\0'으로 끝난다는 보장이 없어서(read()로 읽은 바이트 덩어리) strcat이 아닌 길이 n으로 복사
    memcpy(buf + *len, data, n);
    *len += n;
    buf[*len] = '\0'; // 나중에 strstr로 검색하니 항상 문자열로 끝내둔다
}

/* 가로채지 않을 프로그램  */

// 화면을 직접 그리는 프로그램들. 이런 프로그램의 stderr를 파이프로 바꾸면
// 화면 제어가 꼬이거나(vim 경고 등) 터미널인지 검사해서 동작이 달라질 수 있어서 아예 건드리지 말자.
// 끝의 NULL은 "목록 끝" 표시. 개수를 따로 안 세고 NULL 만날 때까지 돈다.
static const char *const no_capture[] = {
    "vim", "vi", "nano", "top", "htop", "less", "more", "man", NULL,
};

int err_should_capture(const char *argv0)
{
    if (argv0 == NULL)
        return 1; // 이름이 없으면 판단할 게 없으니 평소대로 가로챈다

    /* "/usr/bin/vim"처럼 경로가 붙어 오면 strrchr(argv0, '/') 뒤만 보기 */
    // strrchr = 오른쪽(마지막)부터 찾는 strchr. 마지막 '/' 뒤가 프로그램 이름
    // '/'가 없으면 NULL이 오니 그때는 argv0 전체가 이름
    const char *name = strrchr(argv0, '/');
    name = (name != NULL) ? name + 1 : argv0;

    /* no_capture 목록에 있으면 0 */
    // strstr이 아니라 strcmp(완전 일치)인 이유: "vi"로 부분 검색하면 "view", "vimdiff"까지 걸림!!!
    for (int i = 0; no_capture[i] != NULL; i++) {
        if (strcmp(name, no_capture[i]) == 0)
            return 0;
    }
    return 1;
}

/* ⑤ 오타 명령 제안  */

/*
    레벤슈타인거리 : 문자열 a를 b로 바꾸는데 필요한 최소 편집 횟수 

*/
#define NAME_MAX_LEN 32 // 이보다 긴 이름은 명령 오타가 아니라고 보고 비교하지 않는다 (DP 배열 크기)

// 세 수 중 가장 작은 값. 편집 거리 식이 "삭제/삽입/바꾸기 중 최소"라서 필요
static int min3(int a, int b, int c)
{
    int m = (a < b) ? a : b;
    return (m < c) ? m : c;
}

/* a와 b의 편집 거리(삽입, 삭제, 바꾸기 횟수). 명령 이름은 짧으니 2차원 배열 DP로 충분하다 */
static int edit_distance(const char *a, const char *b)
{
    /*   d[i][j] = a의 앞 i글자를 b의 앞 j글자로 바꾸는 최소 횟수
     *   d[i][0] = i, d[0][j] = j
     *   d[i][j] = min(d[i-1][j] + 1, d[i][j-1] + 1, d[i-1][j-1] + (a[i-1] != b[j-1]))
     *   길이 32 넘는 이름은 큰 값 반환 */
    int la = (int)strlen(a);
    int lb = (int)strlen(b);

    if (la > NAME_MAX_LEN || lb > NAME_MAX_LEN)
        return 99; // 99는 "절대 제안 안 함". err_suggest는 2 이하만 쓰니까

    // 배열을 길이+1로 잡는 이유: 0행/0열은 "빈 문자열"을 뜻하는 칸이라 한 칸이 더 필요하다
    // 최대 33x33 int = 약 4KB라 스택에 둬도 괜찮다 (malloc 필요 없음)
    int d[NAME_MAX_LEN + 1][NAME_MAX_LEN + 1];

    for (int i = 0; i <= la; i++)
        d[i][0] = i; // a의 앞 i글자 → 빈 문자열: i글자를 전부 지워야 하니 i번
    for (int j = 0; j <= lb; j++)
        d[0][j] = j; // 빈 문자열 → b의 앞 j글자: j글자를 전부 넣어야 하니 j번

    // 작은 문제(짧은 앞부분)부터 채워서 큰 문제를 푼다. d[i][j]는 왼쪽/위/왼쪽위 칸만 보면 된다
    for (int i = 1; i <= la; i++) {
        for (int j = 1; j <= lb; j++) {
            // 문자열은 0부터, 표는 1부터 세서 i번째 글자 = a[i-1]
            int cost = (a[i - 1] != b[j - 1]); // 같으면 0(그냥 통과), 다르면 1(바꾸기)
            d[i][j] = min3(d[i - 1][j] + 1,    // a의 i번째 글자 삭제
                           d[i][j - 1] + 1,    // b의 j번째 글자 삽입
                           d[i - 1][j - 1] + cost); // 바꾸기 (같으면 공짜)

            // 이웃한 두 글자가 뒤바뀐 경우(sl ↔ ls)를 1번으로 친다 (Damerau 방식)
            // 이게 없으면 sl→ls가 거리 2(바꾸기 2번)라서 rm, cd와 동점이 되고,
            // 후보 목록 순서에 따라 엉뚱하게 "rm"을 제안할 수 있다.
            // 조건: a의 끝 두 글자가 b의 끝 두 글자를 뒤집은 것과 같을 때
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] &&
                d[i - 2][j - 2] + 1 < d[i][j])
                d[i][j] = d[i - 2][j - 2] + 1;
        }
    }
    return d[la][lb]; // 표의 오른쪽 아래 = a 전체 → b 전체의 최소 횟수
}

int err_suggest(const char *typo, const char *const *cands, int n, char *out, size_t cap)
{
    int best = -1, best_d = 3; /* 거리 2 이하만 제안 */

    if (cap > 0)
        out[0] = '\0';
    for (int i = 0; i < n; i++) {
        int d = edit_distance(typo, cands[i]);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    if (best < 0)
        return 0;
    snprintf(out, cap, "%s", cands[best]);
    return 1;
}
