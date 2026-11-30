/*
 * test_isolate.c — 격리 실행 끝-끝 테스트 (진짜 ./safesh를 가짜 터미널에서 친다)
 *
 *   make test, 또는 레포 맨 위에서 ./build/test_isolate
 *
 * 격리는 fork, namespace, mount, 되돌리기, 키 입력 묻기가 다 엮여 있다. 그래서 함수를
 * 하나씩 부르기보다 셸을 통째로 띄워 사람처럼 치는 쪽이 확실하다.
 *   forkpty로 가짜 터미널을 만들고 → 거기에 ./safesh를 띄우고
 *   → 글자를 보낸 뒤 → 화면에 원하는 글이 나올 때까지 읽는다
 *
 * AppArmor 프로필(tools/install-apparmor.sh)이 없으면 격리가 막히므로 SKIP 한다.
 * 프로필은 /home 아래의 "safesh"라는 이름에만 허용하므로 ./safesh를 그대로 띄운다.
 */
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int pass, fail;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (cond) {                                                                                \
            pass++;                                                                                \
            printf("PASS  %s\n", msg);                                                             \
        } else {                                                                                   \
            fail++;                                                                                \
            printf("FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__);                                \
        }                                                                                          \
    } while (0)

static int M; /* 가짜 터미널의 우리 쪽 끝. 쓰면 셸의 키 입력, 읽으면 셸의 화면 */
static char buf[1 << 16]; /* 아직 확인 안 한 화면 내용 */
static size_t bufn;
static char seen[1 << 16]; /* 마지막 expect가 찾은 곳까지의 화면 내용 */

/* 화면에 a나 b가 나올 때까지 읽는다 (최대 5초). 반환: 1 a, 2 b, 0 시간 초과
 * 찾은 곳까지는 seen으로 옮기고, 그 뒤는 다음 expect를 위해 남긴다 */
static int expect2(const char *a, const char *b)
{
    for (;;) {
        char *hit = NULL;
        int which = 0;

        buf[bufn] = '\0';
        if ((hit = strstr(buf, a)))
            which = 1;
        else if (b && (hit = strstr(buf, b)))
            which = 2;
        if (which) {
            size_t end = hit - buf + strlen(which == 1 ? a : b);

            memcpy(seen, buf, end);
            seen[end] = '\0';
            memmove(buf, buf + end, bufn - end);
            bufn -= end;
            return which;
        }

        struct pollfd p = {M, POLLIN, 0};
        if (poll(&p, 1, 5000) <= 0)
            return 0;
        if (bufn >= sizeof buf - 4096) { /* 넘치면 앞 절반을 버린다 */
            memmove(buf, buf + bufn / 2, bufn - bufn / 2);
            bufn -= bufn / 2;
        }
        ssize_t n = read(M, buf + bufn, sizeof buf - 1 - bufn);
        if (n <= 0)
            return 0;
        bufn += n;
    }
}

static int expect(const char *want)
{
    return expect2(want, NULL) == 1;
}

static void type(const char *s)
{
    if (write(M, s, strlen(s)) < 0)
        perror("write");
}

static void put(const char *name, const char *text)
{
    FILE *f = fopen(name, "w");
    fputs(text, f);
    fclose(f);
}

static int has(const char *name, const char *text)
{
    char b[256] = "";
    FILE *f = fopen(name, "r");
    if (!f)
        return 0;
    size_t n = fread(b, 1, sizeof b - 1, f);
    b[n] = '\0';
    fclose(f);
    return strcmp(b, text) == 0;
}

static int exists(const char *name)
{
    struct stat st;
    return lstat(name, &st) == 0;
}

static int is_dir(const char *name)
{
    struct stat st;
    return lstat(name, &st) == 0 && S_ISDIR(st.st_mode);
}

/* 임시 층 폴더가 비었나 (반영이든 버림이든 끝나면 지워져야 한다) */
static int iso_empty(const char *iso)
{
    char cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "[ -z \"$(ls -A '%s')\" ]", iso);
    return system(cmd) == 0;
}

/* 처음 상태: a.txt, b.txt, d/x */
static void reset(void)
{
    if (system("rm -rf a.txt b.txt n.txt d") != 0)
        fprintf(stderr, "정리 실패\n");
    put("a.txt", "A");
    put("b.txt", "B");
    mkdir("d", 0755);
    put("d/x", "X");
}

static int original(void)
{
    return has("a.txt", "A") && has("b.txt", "B") && !exists("n.txt") && has("d/x", "X");
}

int main(void)
{
    char top[] = "/tmp/test_isolate_XXXXXX", safesh[PATH_MAX], work[PATH_MAX + 8],
         iso[PATH_MAX + 8], home[PATH_MAX + 8], cmd[PATH_MAX + 16];
    pid_t pid;
    int st;

    if (!getcwd(safesh, sizeof safesh - 8) || !mkdtemp(top)) {
        perror("준비");
        return 1;
    }
    strcat(safesh, "/safesh");
    snprintf(work, sizeof work, "%s/w", top);    /* 격리할 폴더 (명령을 치는 곳) */
    snprintf(iso, sizeof iso, "%s/iso", top);    /* 임시 층. work 밖이어야 한다 */
    snprintf(home, sizeof home, "%s/home", top); /* 되돌리기 저널과 백업 */
    mkdir(work, 0755);
    mkdir(iso, 0700);
    setenv("SAFESH_ISO_DIR", iso, 1);
    setenv("SAFESH_HOME", home, 1);
    if (!getenv("TERM"))
        setenv("TERM", "xterm", 1);

    /* 격리로 돌릴 스크립트는 work 밖에 둔다 (따옴표 없이 "격리 sh ../job.sh"로 친다) */
    snprintf(cmd, sizeof cmd, "%s/job.sh", top);
    put(cmd, "rm a.txt\necho NEW > n.txt\necho MOD > b.txt\nrm -rf d\n");
    snprintf(cmd, sizeof cmd, "%s/job2.sh", top);
    put(cmd, "rm -rf d\nmkdir d\necho Z > d/z\nrm b.txt\nmkdir b.txt\n");

    if (chdir(work) < 0) {
        perror("chdir");
        return 1;
    }
    reset();

    struct winsize ws = {24, 120, 0, 0};
    pid = forkpty(&M, NULL, NULL, &ws);
    if (pid < 0) {
        perror("forkpty");
        return 1;
    }
    if (pid == 0) {
        execl(safesh, "safesh", (char *)NULL);
        _exit(127);
    }

    if (!expect("safesh> ")) {
        printf("FAIL  safesh가 뜨지 않음 (%s)\n", safesh);
        return 1;
    }

    printf("── 버림 ──\n");
    type("격리 sh ../job.sh\r");
    int r = expect2("버리려면", "격리 준비 실패");
    if (r == 2) {
        printf("SKIP  격리를 쓸 수 없음 (tools/install-apparmor.sh를 실행했나요?)\n");
        printf("\n%d PASS, %d FAIL\n", pass, fail);
        kill(pid, SIGKILL);
        return 0;
    }
    CHECK(r == 1, "격리 실행 → 반영할지 묻는다");
    CHECK(strstr(seen, "- 지움") && strstr(seen, "a.txt") && strstr(seen, "d/"),
          "목록에 지움 (a.txt, d/)");
    CHECK(strstr(seen, "+ 새로 생김") && strstr(seen, "n.txt"), "목록에 새로 생김 (n.txt)");
    CHECK(strstr(seen, "~ 내용 바뀜") && strstr(seen, "b.txt"), "목록에 내용 바뀜 (b.txt)");
    CHECK(original(), "묻는 동안 진짜 폴더는 그대로");
    type("n");
    CHECK(expect("버렸어요"), "다른 키 → 버림");
    CHECK(original(), "버린 뒤에도 진짜 폴더는 그대로");
    CHECK(iso_empty(iso), "버린 뒤 임시 층이 지워짐");

    printf("── 반영 → 되돌리기 ──\n");
    expect("safesh> ");
    type("격리 sh ../job.sh\r");
    CHECK(expect("버리려면"), "다시 격리 실행");
    type("\r");
    CHECK(expect("반영함: 변경 #"), "Enter → 반영, 변경 번호를 알려 줌");
    CHECK(!exists("a.txt") && has("n.txt", "NEW\n") && has("b.txt", "MOD\n") && !exists("d"),
          "진짜 폴더에 반영됨");
    CHECK(iso_empty(iso), "반영 뒤 임시 층이 지워짐");
    expect("safesh> ");
    type("되돌리기\r");
    CHECK(expect("되돌렸어요"), "되돌리기");
    CHECK(original(), "반영한 것이 전부 원래대로");

    printf("── 통째로 바뀜 (지웠다가 다시 만든 폴더, 파일 → 폴더) ──\n");
    expect("safesh> ");
    type("격리 sh ../job2.sh\r");
    CHECK(expect("버리려면"), "격리 실행");
    CHECK(strstr(seen, "~ 통째로 바뀜") && strstr(seen, "d/") && strstr(seen, "b.txt/"),
          "목록에 통째로 바뀜 (d/, b.txt/)");
    type("\r");
    CHECK(expect("반영함"), "반영");
    CHECK(has("d/z", "Z\n") && !exists("d/x") && is_dir("b.txt"),
          "폴더 d는 새 내용만, b.txt는 폴더로");
    expect("safesh> ");
    type("되돌리기\r");
    CHECK(expect("되돌렸어요") && original(), "되돌리기 → 원래대로");

    printf("── 바뀐 것 없음 ──\n");
    expect("safesh> ");
    type("격리 ls\r");
    CHECK(expect("바뀐 파일이 없어요"), "묻지 않고 끝남");
    CHECK(iso_empty(iso), "임시 층이 지워짐");

    expect("safesh> ");
    type("exit\r");
    if (waitpid(pid, &st, 0) < 0 || !WIFEXITED(st))
        kill(pid, SIGKILL);

    printf("\n%d PASS, %d FAIL\n", pass, fail);
    if (chdir("/") == 0) {
        snprintf(cmd, sizeof cmd, "chmod -R u+rwx %s; rm -rf %s", top, top);
        if (system(cmd) != 0)
            fprintf(stderr, "임시 폴더 정리 실패: %s\n", top);
    }
    return fail ? 1 : 0;
}
