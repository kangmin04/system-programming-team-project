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
