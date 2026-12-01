#define _POSIX_C_SOURCE 200809L
#include "lineedit.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const struct {
    const char *cmd, *desc;
} hints[] = {{"cd", "폴더 이동"},
             {"ls", "파일 목록 보기"},
             {"pwd", "현재 경로 보기"},
             {"cat", "파일 내용 보기"},
             {"rm", "파일 삭제 (되돌리기 확인)"},
             {"mv", "파일 이동/이름 변경"},
             {"cp", "파일 복사"},
             {"mkdir", "폴더 생성"},
             {"grep", "문자열 검색"},
             {"echo", "문자열 출력"},
             {"touch", "파일 생성"},
             {"find", "파일 검색"},
             {"wc", "줄/단어 수 세기"},
             {"rmdir", "빈 폴더 삭제"},
             {"head", "파일 앞부분 보기"},
             {"tail", "파일 뒷부분 보기"},
             {"less", "파일을 한 화면씩 보기"},
             {"more", "파일을 한 화면씩 보기"},
             {"sort", "줄 정렬"},
             {"uniq", "연달아 겹치는 줄 없애기"},
             {"chmod", "권한 바꾸기"},
             {"chown", "소유자 바꾸기"},
             {"ln", "링크 만들기"},
             {"diff", "두 파일 비교"},
             {"man", "명령 설명서 보기"},
             {"vim", "텍스트 편집기"},
             {"nano", "쉬운 텍스트 편집기"},
             {"top", "실행 중인 프로그램을 실시간으로 보기"},
             {"ps", "실행 중인 프로그램 목록"},
             {"kill", "프로그램에 종료 신호 보내기"},
             {"sleep", "정해진 시간 동안 기다리기"},
             {"which", "명령 파일 위치 찾기"},
             {"whoami", "지금 사용자 이름 보기"},
             {"date", "날짜와 시각 보기"},
             {"df", "디스크 남은 공간 보기"},
             {"du", "폴더가 차지하는 용량 보기"},
             {"tar", "파일 묶기, 풀기"},
             {"gcc", "C 컴파일러"},
             {"make", "Makefile대로 빌드"},
             {"git", "버전 관리"},
             {"python3", "파이썬 실행"},
             {"clear", "화면 지우기"},
             {"exit", "셸 종료"},
             {"undo", "최근 변경 되돌리기"},
             {"되돌리기", "최근 변경 되돌리기"},
             {"timeline", "변경 타임라인 열기 (F2)"},
             {"타임라인", "변경 타임라인 열기 (F2)"}};
const char *line_hint(const char *cmd)
{
    for (size_t i = 0; i < sizeof hints / sizeof *hints; i++)
        if (strcmp(cmd, hints[i].cmd) == 0)
            return hints[i].desc;
    return NULL;
}

/* 옵션·서브커맨드 해설. opt는 사용자가 치는 모양 그대로 적는다.
 *   "-l"     짧은 옵션. "-la"처럼 붙여 써도 글자 하나씩 나눠서 찾는다.
 *   "--all"  긴 옵션. "--color=auto"는 '=' 앞까지만 보고 찾는다.
 *   "-name"  find처럼 '-' 하나로 시작하는 긴 옵션. 통째로 먼저 찾으므로 나뉘지 않는다.
 *   "status" '-' 없는 단어. 명령 뒤 첫 단어일 때만 찾는다 (git status, ps aux, chmod 755).
 * danger가 1인 옵션이 하나라도 있으면 힌트 맨 앞에 ⚠️를 붙인다. */
// clang-format off
static const struct {
    const char *cmd, *opt, *desc;
    int danger;
} opt_hints[] = {
    {"ls", "-l", "자세히", 0},
    {"ls", "-a", "숨김 파일까지", 0},
    {"ls", "--all", "숨김 파일까지", 0},
    {"ls", "-h", "크기를 KB·MB로", 0},
    {"ls", "-R", "하위 폴더까지", 0},
    {"ls", "-t", "최근 수정 순", 0},
    {"ls", "-S", "큰 파일 순", 0},
    {"ls", "-r", "거꾸로", 0},
    {"cd", "..", "위 폴더로", 0},
    {"cd", "~", "홈 폴더로", 0},
    {"cd", "-", "방금 있던 폴더로", 0},
    {"cat", "-n", "줄 번호 붙이기", 0},
    {"cat", "-A", "탭·줄 끝 같은 숨은 글자 보기", 0},
    {"echo", "-n", "줄바꿈 없이", 0},
    {"echo", "-e", "\\n 같은 기호 해석", 0},
    {"rm", "-r", "폴더째 삭제", 1},
    {"rm", "-R", "폴더째 삭제", 1},
    {"rm", "--recursive", "폴더째 삭제", 1},
    {"rm", "-f", "묻지 않고 삭제", 1},
    {"rm", "--force", "묻지 않고 삭제", 1},
    {"rm", "-i", "하나씩 물어보기", 0},
    {"rm", "-v", "지운 파일 보여주기", 0},
    {"mv", "-i", "덮어쓰기 전에 묻기", 0},
    {"mv", "-f", "묻지 않고 덮어쓰기", 1},
    {"mv", "-n", "있는 파일은 덮어쓰지 않기", 0},
    {"mv", "-v", "옮긴 파일 보여주기", 0},
    {"cp", "-r", "폴더째 복사", 0},
    {"cp", "-R", "폴더째 복사", 0},
    {"cp", "-i", "덮어쓰기 전에 묻기", 0},
    {"cp", "-p", "권한·시각 유지", 0},
    {"cp", "-v", "복사한 파일 보여주기", 0},
    {"mkdir", "-p", "중간 폴더까지 한 번에", 0},
    {"mkdir", "-v", "만든 폴더 보여주기", 0},
    {"rmdir", "-p", "비면 위 폴더까지 삭제", 0},
    {"grep", "-i", "대소문자 무시", 0},
    {"grep", "-r", "폴더 안 전부", 0},
    {"grep", "-R", "폴더 안 전부", 0},
    {"grep", "-n", "줄 번호", 0},
    {"grep", "-v", "안 맞는 줄만", 0},
    {"grep", "-c", "맞는 줄 수만", 0},
    {"grep", "-l", "파일 이름만", 0},
    {"grep", "-w", "단어 단위로", 0},
    {"grep", "-E", "확장 정규식", 0},
    {"find", "-name", "이름으로", 0},
    {"find", "-iname", "대소문자 무시하고 이름으로", 0},
    {"find", "-type", "종류로 (f 파일, d 폴더)", 0},
    {"find", "-size", "크기로", 0},
    {"find", "-mtime", "수정한 날짜로", 0},
    {"find", "-exec", "찾은 것마다 명령 실행", 0},
    {"find", "-delete", "찾은 것 삭제", 1},
    {"wc", "-l", "줄 수만", 0},
    {"wc", "-w", "단어 수만", 0},
    {"wc", "-c", "바이트 수만", 0},
    {"wc", "-m", "글자 수만", 0},
    {"head", "-n", "줄 수 지정", 0},
    {"head", "-c", "바이트 수 지정", 0},
    {"tail", "-n", "줄 수 지정", 0},
    {"tail", "-c", "바이트 수 지정", 0},
    {"tail", "-f", "늘어나는 내용 계속 보기 (Ctrl+C로 끝)", 0},
    {"less", "-N", "줄 번호", 0},
    {"sort", "-n", "숫자 순", 0},
    {"sort", "-r", "거꾸로", 0},
    {"sort", "-u", "겹치는 줄 빼기", 0},
    {"sort", "-k", "기준 칸 지정", 0},
    {"sort", "-h", "크기(1K, 2M) 순", 0},
    {"uniq", "-c", "몇 번 겹쳤는지 세기", 0},
    {"uniq", "-d", "겹친 줄만", 0},
    {"uniq", "-u", "한 번만 나온 줄만", 0},
    {"chmod", "+x", "실행 권한 주기", 0},
    {"chmod", "-x", "실행 권한 빼기", 0},
    {"chmod", "u+x", "주인에게 실행 권한 주기", 0},
    {"chmod", "-R", "하위 폴더까지", 0},
    {"chmod", "755", "주인은 모두, 나머지는 읽기·실행", 0},
    {"chmod", "644", "주인은 읽기·쓰기, 나머지는 읽기만", 0},
    {"chmod", "600", "주인만 읽기·쓰기", 0},
    {"chmod", "777", "누구나 모든 권한", 1},
    {"chown", "-R", "하위 폴더까지", 0},
    {"ln", "-s", "바로가기(심볼릭 링크)", 0},
    {"ln", "-f", "있으면 덮어쓰기", 0},
    {"diff", "-u", "바뀐 곳 앞뒤 같이 보기", 0},
    {"diff", "-r", "폴더째 비교", 0},
    {"diff", "-q", "다른지 여부만", 0},
    {"man", "-k", "키워드로 설명서 찾기", 0},
    {"ps", "aux", "모든 프로그램 자세히", 0},
    {"ps", "-ef", "모든 프로그램 자세히", 0},
    {"ps", "-e", "모든 프로그램", 0},
    {"ps", "-f", "자세히", 0},
    {"kill", "-9", "강제 종료", 1},
    {"kill", "-KILL", "강제 종료", 1},
    {"kill", "-15", "정상 종료 요청", 0},
    {"kill", "-l", "신호 목록 보기", 0},
    {"which", "-a", "찾은 위치 전부", 0},
    {"df", "-h", "읽기 쉬운 크기로", 0},
    {"df", "-T", "파일 시스템 종류", 0},
    {"du", "-h", "읽기 쉬운 크기로", 0},
    {"du", "-s", "합계만", 0},
    {"du", "-a", "파일까지", 0},
    {"du", "-d", "깊이 지정", 0},
    {"tar", "-c", "묶기", 0},
    {"tar", "-x", "풀기", 0},
    {"tar", "-t", "안에 든 목록 보기", 0},
    {"tar", "-z", "gzip 압축", 0},
    {"tar", "-j", "bzip2 압축", 0},
    {"tar", "-v", "진행 상황 보기", 0},
    {"tar", "-f", "묶음 파일 이름 지정", 0},
    {"tar", "-C", "풀 위치 지정", 0},
    {"gcc", "-o", "결과 파일 이름 지정", 0},
    {"gcc", "-c", "링크 없이 .o만", 0},
    {"gcc", "-g", "디버깅 정보 넣기", 0},
    {"gcc", "-Wall", "경고 켜기", 0},
    {"gcc", "-Wextra", "경고 더 켜기", 0},
    {"gcc", "-O2", "최적화", 0},
    {"gcc", "-std", "C 표준 버전 지정", 0},
    {"make", "-j", "여러 작업 동시에", 0},
    {"make", "-C", "다른 폴더에서 실행", 0},
    {"make", "-n", "실행하지 않고 할 일만 보기", 0},
    {"make", "clean", "빌드 결과 지우기", 0},
    {"python3", "-m", "모듈 실행", 0},
    {"python3", "-c", "코드 바로 실행", 0},
    {"python3", "-i", "실행 뒤 대화 모드", 0},
    {"git", "status", "바뀐 파일 상태 보기", 0},
    {"git", "add", "커밋할 파일 담기", 0},
    {"git", "commit", "담은 변경 기록하기", 0},
    {"git", "push", "원격 저장소에 올리기", 0},
    {"git", "pull", "원격 저장소에서 받아 합치기", 0},
    {"git", "fetch", "원격 변경 받아만 오기", 0},
    {"git", "log", "커밋 기록 보기", 0},
    {"git", "diff", "바뀐 내용 보기", 0},
    {"git", "switch", "브랜치 바꾸기", 0},
    {"git", "checkout", "브랜치 바꾸기·파일 되돌리기", 0},
    {"git", "branch", "브랜치 목록·만들기", 0},
    {"git", "merge", "다른 브랜치 합치기", 0},
    {"git", "restore", "파일 되돌리기", 0},
    {"git", "stash", "바뀐 내용 잠깐 치워 두기", 0},
    {"git", "reset", "커밋·담기 되돌리기", 0},
    {"git", "clone", "저장소 복사해 오기", 0},
    {"git", "init", "새 저장소 만들기", 0},
    {"git", "-m", "메시지 지정", 0},
    {"git", "-b", "새 브랜치 만들면서 이동", 0},
    {"git", "--oneline", "한 줄씩 짧게", 0},
    {"git", "-f", "강제로", 1},
    {"git", "--force", "강제로", 1},
    {"git", "--hard", "작업 내용까지 모두 되돌리기", 1},
};
// clang-format on

#define HINT_MAX_OPTS 16 /* 힌트 한 줄에 붙이는 옵션 해설 최대 개수 */

struct opt_found {
    int idx[HINT_MAX_OPTS];
    int n, danger;
};

/* cmd의 key 옵션을 찾아 found에 넣는다. 이미 넣은 항목은 다시 넣지 않는다. 반환: 찾았으면 1 */
static int add_opt(struct opt_found *f, const char *cmd, const char *key)
{
    for (int i = 0; i < (int)(sizeof opt_hints / sizeof *opt_hints); i++) {
        if (strcmp(opt_hints[i].cmd, cmd) != 0 || strcmp(opt_hints[i].opt, key) != 0)
            continue;
        for (int j = 0; j < f->n; j++)
            if (f->idx[j] == i)
                return 1;
        if (f->n < HINT_MAX_OPTS) {
            f->idx[f->n++] = i;
            f->danger |= opt_hints[i].danger;
        }
        return 1;
    }
    return 0;
}

/* "-la" → "-l", "-a"를 하나씩 찾는다 */
static void add_letters(struct opt_found *f, const char *cmd, const char *letters)
{
    for (const char *p = letters; *p; p++) {
        char key[3] = {'-', *p, '\0'};
        add_opt(f, cmd, key);
    }
}

/* res 뒤에 " · 옵션: -l -a ..."를 붙인다. '-'로 시작하는 옵션만 모으고, 이미 친 옵션(f)과
 * '-' 그 자체(cd -)는 뺀다. 그런 옵션이 하나도 없으면 아무것도 붙이지 않는다. */
static void append_opt_names(char *res, size_t cap, int off, const char *cmd,
                             const struct opt_found *f)
{
    int first = 1;
    for (int i = 0; i < (int)(sizeof opt_hints / sizeof *opt_hints); i++) {
        if (off <= 0 || (size_t)off >= cap)
            return;
        if (strcmp(opt_hints[i].cmd, cmd) != 0 || opt_hints[i].opt[0] != '-' ||
            opt_hints[i].opt[1] == '\0')
            continue;
        int typed = 0;
        for (int j = 0; j < f->n; j++)
            if (f->idx[j] == i)
                typed = 1;
        if (typed)
            continue;
        off += snprintf(res + off, cap - off, "%s%s", first ? " · 옵션: " : " ", opt_hints[i].opt);
        first = 0;
    }
}

/* 줄 전체를 보고 힌트를 만든다. 예: "ls -la" → "파일 목록 보기 · -l 자세히 · -a 숨김 파일까지"
 * 줄이 "ls -"처럼 '-' 하나로 끝나면 쓸 수 있는 옵션 이름을 나열한다.
 *   "ls -" → "파일 목록 보기 · 옵션: -l -a --all -h -R -t -S -r"
 * 첫 '|' 앞까지만 본다. 첫 단어가 hints[]에 없으면 NULL. 돌려주는 문자열은 다음 호출 때 바뀐다. */
const char *line_hint_full(const char *line)
{
    static char res[1024];
    char buf[512], *save;
    size_t n = strcspn(line, "|");

    if (n >= sizeof buf)
        n = sizeof buf - 1;
    memcpy(buf, line, n);
    buf[n] = '\0';

    /* 지금 치고 있는 단어가 '-' 하나뿐인가. "ls - "처럼 뒤에 공백이 있으면 다 친 단어라서 아니다.
     * '|'가 있으면 마지막 단어는 파이프 뒤 명령의 것이라 보지 않는다. strtok_r가 buf를 바꾸기 전에 본다. */
    int listing =
        line[n] == '\0' && n >= 2 && buf[n - 1] == '-' && (buf[n - 2] == ' ' || buf[n - 2] == '\t');

    const char *cmd = strtok_r(buf, " \t", &save);
    const char *base = cmd ? line_hint(cmd) : NULL;
    if (!base)
        return NULL;

    struct opt_found f = {.n = 0, .danger = 0};
    int first_word = 1, pos = 0; /* pos: 명령 뒤 몇 번째 단어인지 (0부터) */
    for (char *w = strtok_r(NULL, " \t", &save); w; w = strtok_r(NULL, " \t", &save), pos++) {
        if (w[0] == '-') {
            char *eq = strchr(w, '=');
            if (eq)
                *eq = '\0';
            if (add_opt(&f, cmd, w)) /* "-name", "-9", "--all"처럼 통째로 있는 옵션 */
                continue;
            if (w[1] && w[1] != '-')
                add_letters(&f, cmd, w + 1);
        } else if (first_word) {
            first_word = 0;
            /* tar xzf처럼 '-' 없이 붙여 쓴 옵션. 명령 바로 뒤일 때만 쪼갠다.
             * "tar -xzf a.tgz"의 a.tgz까지 쪼개면 t가 -t(목록 보기)로 잘못 잡힌다. */
            if (!add_opt(&f, cmd, w) && pos == 0 && strcmp(cmd, "tar") == 0)
                add_letters(&f, cmd, w);
        }
    }

    int off = snprintf(res, sizeof res, "%s%s", f.danger ? "⚠️ " : "", base);
    for (int i = 0; i < f.n && off > 0 && (size_t)off < sizeof res; i++)
        off += snprintf(res + off, sizeof res - off, " · %s %s", opt_hints[f.idx[i]].opt,
                        opt_hints[f.idx[i]].desc);
    if (listing)
        append_opt_names(res, sizeof res, off, cmd, &f);
    return res;
}

static int exists(char out[][256], int n, const char *s)
{
    for (int i = 0; i < n; i++)
        if (strcmp(out[i], s) == 0)
            return 1;
    return 0;
}
static void scan(const char *dir, const char *prefix, int only_exec, char out[][256], int max,
                 int *count)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    size_t len = strlen(prefix);
    while ((e = readdir(d)) && *count < max) {
        if (strncmp(e->d_name, prefix, len) != 0)
            continue;
        if (!len && e->d_name[0] == '.')
            continue;
        char path[4096];
        struct stat st;
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path)
            continue;
        if (stat(path, &st) < 0)
            continue;
        if (only_exec && (!S_ISREG(st.st_mode) || access(path, X_OK) != 0))
            continue;
        char name[256];
        snprintf(name, sizeof name, "%.*s%s", (int)(sizeof name - 2), e->d_name,
                 (!only_exec && S_ISDIR(st.st_mode)) ? "/" : "");
        if (!exists(out, *count, name))
            strcpy(out[(*count)++], name);
    }
    closedir(d);
}
int complete_candidates(const char *prefix, int command_position, char out[][256], int max)
{
    if (!prefix || !out || max <= 0)
        return 0;
    int n = 0;
    const char *slash = strrchr(prefix, '/');
    if (!command_position || slash) {
        char dir[4096], part[256];
        if (slash) {
            size_t d = (size_t)(slash - prefix);
            if (d >= sizeof dir)
                return 0;
            if (d == 0)
                strcpy(dir, "/");
            else {
                memcpy(dir, prefix, d);
                dir[d] = 0;
            }
            snprintf(part, sizeof part, "%s", slash + 1);
        } else {
            strcpy(dir, ".");
            snprintf(part, sizeof part, "%s", prefix);
        }
        char tmp[128][256];
        int count = 0;
        scan(dir, part, 0, tmp, 128, &count);
        for (int i = 0; i < count && n < max; i++) {
            if (slash) {
                size_t d = (size_t)(slash - prefix) + 1;
                if (d + strlen(tmp[i]) >= 256)
                    continue;
                memcpy(out[n], prefix, d);
                strcpy(out[n] + d, tmp[i]);
            } else
                strcpy(out[n], tmp[i]);
            n++;
        }
    } else {
        for (size_t i = 0; i < sizeof hints / sizeof *hints && n < max; i++)
            if (strncmp(hints[i].cmd, prefix, strlen(prefix)) == 0 && !exists(out, n, hints[i].cmd))
                strcpy(out[n++], hints[i].cmd);
        const char *path = getenv("PATH");
        if (path) {
            char *copy = strdup(path);
            if (copy) {
                char *cur = copy;
                while (cur && n < max) {
                    char *sep = strchr(cur, ':');
                    if (sep)
                        *sep = 0;
                    scan(*cur ? cur : ".", prefix, 1, out, max, &n);
                    cur = sep ? sep + 1 : NULL;
                }
                free(copy);
            }
        }
    }
    return n;
}
size_t complete_common_prefix(char cand[][256], int n)
{
    if (n <= 0)
        return 0;
    size_t k = strlen(cand[0]);
    for (int i = 1; i < n; i++) {
        size_t j = 0;
        while (j < k && cand[i][j] == cand[0][j])
            j++;
        k = j;
    }
    /* "가나"와 "가다"처럼 다음 글자의 첫 바이트가 같으면 글자 중간에서 멈춘다.
     * 이어지는 바이트(10xxxxxx) 앞에서 끊긴 것이면 그 글자 시작까지 물러난다. */
    while (k && ((unsigned char)cand[0][k] & 0xC0) == 0x80)
        k--;
    return k;
}
