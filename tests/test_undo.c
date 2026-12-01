/*
 * test_undo.c — undo.c 혼자 테스트
 *
 * 빌드: gcc -Wall -Wextra -g -Iinclude -pthread -o build/test_undo tests/test_undo.c src/undo.c
 * 임시 폴더를 만들어 그 안에서만 파일을 만들고 지운다. SAFESH_HOME도 그 안을 쓴다.
 */
#include "undo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

/* 파서 대신 손으로 Pipeline을 채운다. 토큰은 공백 하나로 구분, | < > >> 지원 */
static void mk(Pipeline *pl, const char *line)
{
    memset(pl, 0, sizeof *pl);
    snprintf(pl->buf, sizeof pl->buf, "%s", line);
    pl->n = 1;
    Cmd *c = &pl->cmds[0];
    int argc = 0;

    for (char *t = strtok(pl->buf, " "); t; t = strtok(NULL, " ")) {
        if (strcmp(t, "|") == 0) {
            c = &pl->cmds[pl->n++];
            argc = 0;
        } else if (strcmp(t, ">") == 0 || strcmp(t, ">>") == 0) {
            c->append = (t[1] == '>');
            c->out = strtok(NULL, " ");
        } else if (strcmp(t, "<") == 0) {
            c->in = strtok(NULL, " ");
        } else {
            c->argv[argc++] = t;
        }
    }
}

static void put(const char *name, const char *text)
{
    FILE *f = fopen(name, "w");
    fputs(text, f);
    fclose(f);
}

static int has(const char *name, const char *text)
{
    char buf[256] = "";
    FILE *f = fopen(name, "r");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
    return strcmp(buf, text) == 0;
}

static int exists(const char *name)
{
    struct stat st;
    return lstat(name, &st) == 0;
}

static int ends_with(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcmp(s + a - b, tail) == 0;
}

static UndoPlan P;

static int plan(const char *line)
{
    Pipeline pl;
    mk(&pl, line);
    undo_plan(&pl, &P);
    return P.n;
}

/* 분석 → 백업 → 진짜 실행(system) */
static int run(const char *line)
{
    Pipeline pl;
    mk(&pl, line);
    undo_plan(&pl, &P);
    int id = undo_backup(&P, line);
    if (id >= 0 && system(line) == -1)
        return -1;
    return id;
}

static void test_plan(void)
{
    printf("── ① undo_plan ──\n");
    put("a", "A");
    put("b", "B");
    put("c", "C");
    mkdir("project", 0755);
    mkdir("dir", 0755);

    CHECK(plan("rm a b c") == 3 && P.items[0].kind == CH_DEL, "rm a b c → 지움 3건");
    CHECK(plan("rm -rf project/") == 1 && ends_with(P.items[0].path, "/project"),
          "rm -rf project/ → 지움 1건, 옵션 제외, 끝 / 제거");
    CHECK(plan("rm project") == 0, "rm 폴더 (-r 없음) → 0건");
    CHECK(plan("rm 없는파일") == 0, "rm 없는 파일 → 0건");
    CHECK(plan("/bin/rm a") == 1, "/bin/rm a → rm으로 인식");
    CHECK(plan("rm -- -x a") == 1, "rm -- 뒤는 파일 이름");
    CHECK(plan("mv a b") == 1 && P.items[0].kind == CH_MOVE && ends_with(P.items[0].dest, "/b"),
          "mv a b → 옮김 1건");
    plan("mv a dir/");
    CHECK(P.n == 0 && P.unsupported == 1, "mv a 폴더/ → 지원 X");
    plan("mv a b c dir");
    CHECK(P.n == 0 && P.unsupported == 1, "mv 인자 3개 이상 → 지원 X");
    CHECK(plan("cp a new") == 1 && P.items[0].kind == CH_NEW, "cp a new(없음) → 새로 생김");
    CHECK(plan("cp a b") == 1 && P.items[0].kind == CH_MOD, "cp a b(있음) → 내용 바뀜");
    CHECK(plan("echo hi > out.txt") == 1 && P.items[0].kind == CH_NEW, "> 없는 파일 → 새로 생김");
    CHECK(plan("echo hi >> a") == 1 && P.items[0].kind == CH_MOD, ">> 있는 파일 → 내용 바뀜");
    CHECK(plan("cat a") == 0, "cat a → 0건");
    CHECK(plan("cat < a | grep x > b") == 1 && ends_with(P.items[0].path, "/b"),
          "cat < a | grep x > b → b만 1건");
    plan("sudo rm a");
    CHECK(P.unsupported == 1, "sudo rm a → 되돌릴 수 없음 표시");
    plan("rm --no-preserve-root a");
    CHECK(P.unsupported == 1, "해석 못 하는 옵션 → 되돌릴 수 없음 표시");
    plan("cp -r project new");
    CHECK(P.n == 0 && P.unsupported == 1, "cp -r → 지원 X");
    plan("cp a dir");
    CHECK(P.n == 0 && P.unsupported == 1, "cp a 폴더 → 지원 X");
}

/* rm -rf가 읽기 전용 폴더에서 막혀 일부만 지운 경우.
 *   top/a, top/sub/g → 지워짐. top/ro/f → 못 지움 → top, top/ro는 남음
 * top이 남아 있어도 지워진 것만 골라 살려야 한다 */
static void partial_rm(const char *top, const char *msg)
{
    char ro[600], f[600], a[600], sub[600], g[600], line[700];
    int saved;

    snprintf(ro, sizeof ro, "%s/ro", top);
    snprintf(f, sizeof f, "%s/ro/f", top);
    snprintf(a, sizeof a, "%s/a", top);
    snprintf(sub, sizeof sub, "%s/sub", top);
    snprintf(g, sizeof g, "%s/sub/g", top);
    mkdir(top, 0755);
    mkdir(ro, 0755);
    mkdir(sub, 0755);
    put(f, "R");
    put(a, "A");
    put(g, "G");
    chmod(ro, 0555);

    /* rm의 "Permission denied"는 예상한 것이라 화면에 안 내보냄 */
    fflush(stderr);
    saved = dup(STDERR_FILENO);
    if (freopen("/dev/null", "w", stderr)) {
        snprintf(line, sizeof line, "rm -rf %s", top);
        run(line);
        fflush(stderr);
        dup2(saved, STDERR_FILENO);
    }
    close(saved);

    CHECK(exists(top) && !exists(a) && !exists(g) && has(f, "R"), "rm -rf가 일부만 지우고 실패함");
    CHECK(undo_last() > 0 && has(a, "A") && has(g, "G") && has(f, "R"), msg);

    chmod(ro, 0755);
    snprintf(line, sizeof line, "rm -rf %s", top);
    if (system(line) != 0)
        fprintf(stderr, "정리 실패: %s\n", top);
}

/* 셸이 만들 수 없는 대상(권한 없는 폴더 안, 경로 중간이 파일)은 "새로 생김"으로 적지 않는다.
 * 적으면 되돌릴 때 같은 이유로 실패해서, 그 앞의 변경까지 영영 못 되돌린다 */
static void test_failed_target(void)
{
    printf("── 만들 수 없는 대상 ──\n");
    put("ft_file", "F");
    CHECK(plan("echo hi > ft_file/x") == 0 && P.unsupported == 0,
          "> 파일/x (경로 중간이 파일) → 메모 없음");
    CHECK(plan("cp ft_file ft_file/x") == 0 && P.unsupported == 0, "cp a 파일/x → 메모 없음");

    if (geteuid() == 0) {
        printf("SKIP  root는 권한 없는 폴더도 열어서 EACCES를 못 만듦\n");
    } else {
        mkdir("ft_locked", 0755);
        chmod("ft_locked", 0);
        CHECK(plan("echo hi > ft_locked/x") == 0, "> 권한 없는 폴더/x → 메모 없음");
        CHECK(plan("cp ft_file ft_locked/x") == 0, "cp a 권한 없는 폴더/x → 메모 없음");

        /* 앞의 rm이 뒤의 실패한 명령에 막히지 않고 되돌려지는지 */
        put("ft_keep", "K");
        run("rm ft_keep");
        run("echo hi > ft_locked/x"); /* sh가 Permission denied를 찍는 게 정상 */
        CHECK(undo_last() > 0 && has("ft_keep", "K"), "실패한 > 뒤에도 앞의 rm 되돌리기");
        chmod("ft_locked", 0755);
        rmdir("ft_locked");
        unlink("ft_keep");
    }
    unlink("ft_file");
}

/* 백업만 하고 명령은 실행하지 않음 = rm -i에서 n을 누른 것과 같음 */
static int backup_only(const char *line)
{
    Pipeline pl;
    mk(&pl, line);
    undo_plan(&pl, &P);
    return undo_backup(&P, line);
}

/* 옆 이름 = <path>.되돌리기-<id> */
static const char *aside(const char *path, int id)
{
    static char out[700];
    snprintf(out, sizeof out, "%s.되돌리기-%d", path, id);
    return out;
}

/* rm으로 지운 자리를 다른 파일이 차지한 뒤 되돌리기. dir 안에서 한다 (. 또는 /dev/shm/...)
 *   새로 만든 파일은 덮지 않고, 원본은 옆 이름으로 살아 있어야 한다
 *   원본이 그대로 남은 경우(rm -i에서 n)는 옆 이름을 만들지 않는다 */
static void name_taken(const char *dir, const char *tag)
{
    char c[600], d[600], dx[600], k[600], line[700], msg[200];
    int id;

    snprintf(c, sizeof c, "%s/taken", dir);
    snprintf(d, sizeof d, "%s/takendir", dir);
    snprintf(dx, sizeof dx, "%s/takendir/x", dir);
    snprintf(k, sizeof k, "%s/kept", dir);

    put(c, "ORIG");
    snprintf(line, sizeof line, "rm %s", c);
    run(line);
    put(c, "NEW");
    id = undo_last();
    snprintf(msg, sizeof msg, "%s지운 뒤 같은 이름 새 파일 → 새 파일 유지, 원본은 옆 이름으로",
             tag);
    CHECK(id > 0 && has(c, "NEW") && has(aside(c, id), "ORIG"), msg);
    unlink(aside(c, id));
    unlink(c);

    mkdir(d, 0755);
    put(dx, "X");
    snprintf(line, sizeof line, "rm -r %s", d);
    run(line);
    put(d, "FILE");
    id = undo_last();
    snprintf(line, sizeof line, "%s/x", aside(d, id));
    snprintf(msg, sizeof msg, "%s지운 폴더 자리에 파일 → 파일 유지, 폴더는 옆 이름으로", tag);
    CHECK(id > 0 && has(d, "FILE") && has(line, "X"), msg);
    snprintf(line, sizeof line, "rm -rf %s %s", d, aside(d, id));
    if (system(line) != 0)
        fprintf(stderr, "정리 실패: %s\n", d);

    put(k, "K");
    snprintf(line, sizeof line, "rm %s", k);
    backup_only(line);
    id = undo_last();
    snprintf(msg, sizeof msg, "%s원본이 그대로 남음(rm -i에서 n) → 옆 이름 안 만듦", tag);
    CHECK(id > 0 && has(k, "K") && !exists(aside(k, id)), msg);
    unlink(k);
}

/* mv a b (b가 원래 있었음) 뒤에 자리가 바뀐 채로 되돌리기. dir 안에서 한다
 *   같은 이름 a를 새로 만듦 → 새 a 유지, 옮겨 간 a는 옆 이름으로, 덮인 b는 b로
 *   mv가 안 일어남(mv -i에서 n) → 아무것도 안 바꾸고 옆 이름도 안 만듦
 *   mv 뒤에 b를 지움 → 막히지 않고 덮인 b를 살림 */
static void move_taken(const char *dir, const char *tag)
{
    char a[600], b[600], line[1300], msg[200];
    int id;

    snprintf(a, sizeof a, "%s/mva", dir);
    snprintf(b, sizeof b, "%s/mvb", dir);
    snprintf(line, sizeof line, "mv %s %s", a, b);

    put(a, "A");
    put(b, "OLDB");
    run(line);
    put(a, "NEWA");
    id = undo_last();
    snprintf(msg, sizeof msg, "%smv 뒤 같은 이름 새 파일 → 새 a 유지, 옮긴 a는 옆 이름, b 복구",
             tag);
    CHECK(id > 0 && has(a, "NEWA") && has(aside(a, id), "A") && has(b, "OLDB"), msg);
    unlink(aside(a, id));

    put(a, "A");
    put(b, "B");
    backup_only(line);
    id = undo_last();
    snprintf(msg, sizeof msg, "%smv가 안 일어남(mv -i에서 n) → 그대로, 옆 이름 안 만듦", tag);
    CHECK(id > 0 && has(a, "A") && has(b, "B") && !exists(aside(a, id)), msg);

    put(b, "OLDB");
    run(line);
    unlink(b);
    id = undo_last();
    snprintf(msg, sizeof msg, "%smv 뒤 b를 지움 → 막히지 않고 덮인 b 복구", tag);
    CHECK(id > 0 && has(b, "OLDB"), msg);
    unlink(a);
    unlink(b);
}

static void test_roundtrip(void)
{
    printf("── ②③ 백업 → 실행 → 되돌리기 ──\n");
    put("a", "A");
    put("b", "B");

    run("rm a");
    CHECK(!exists("a"), "rm a 실행됨");
    CHECK(undo_last() > 0 && has("a", "A"), "되돌리기 → a 복구");

    mkdir("project/sub", 0755);
    put("project/sub/f", "F");
    run("rm -rf project");
    CHECK(undo_last() > 0 && has("project/sub/f", "F"), "rm -rf 폴더 → 안쪽 파일까지 복구");

    run("mv a b");
    CHECK(has("b", "A") && !exists("a"), "mv a b 실행됨 (b 덮임)");
    CHECK(undo_last() > 0 && has("a", "A") && has("b", "B"), "되돌리기 → a 복귀, 덮인 b 복구");

    run("cp a b");
    CHECK(has("b", "A"), "cp a b 실행됨");
    CHECK(undo_last() > 0 && has("b", "B"), "되돌리기 → b 원래 내용");

    run("cp a new");
    CHECK(undo_last() > 0 && !exists("new"), "cp a new 되돌리기 → new 삭제");

    run("echo hi > a");
    CHECK(undo_last() > 0 && has("a", "A"), "> 덮어쓰기 되돌리기");

    run("echo hi >> a");
    CHECK(undo_last() > 0 && has("a", "A"), ">> 덧붙이기 되돌리기");

    run("echo x > out.txt");
    CHECK(undo_last() > 0 && !exists("out.txt"), "> 새 파일 되돌리기 → 삭제");

    /* 여러 번 쌓고 거꾸로 하나씩 */
    run("cp a c1");
    run("cp a c2");
    run("rm b");
    CHECK(undo_last() > 0 && has("b", "B") && exists("c2"), "1번째 되돌리기 → rm b만");
    CHECK(undo_last() > 0 && !exists("c2") && exists("c1"), "2번째 되돌리기 → c2만");
    CHECK(undo_last() > 0 && !exists("c1"), "3번째 되돌리기 → c1");
    CHECK(undo_last() == 0, "더 되돌릴 것 없음 → 0");

    CHECK(run("cat a > /dev/null") == 0, "바뀌는 게 없는 명령 → 백업 안 함(0)");

    if (geteuid() == 0)
        printf("SKIP  root는 읽기 전용 폴더도 지워서 '일부만 지움'을 못 만듦\n");
    else
        partial_rm("half", "일부만 지운 rm -rf → 지워진 것만 복구");
    name_taken(".", "");
    move_taken(".", "");
    CHECK(undo_last() == 0, "더 되돌릴 것 없음 → 0");
}

/* 다른 파일시스템(/dev/shm, tmpfs)에 있는 파일.
 * 백업 폴더(SAFESH_HOME)와 장치가 달라서 rename이 EXDEV로 실패하는 경우 */
static void test_cross_device(void)
{
    char shm[] = "/dev/shm/test_undo_XXXXXX", p[600], q[600], line[1300], to[64], cmd[700];
    struct stat here, there;
    ssize_t n;

    printf("── ④ 다른 파일시스템 ──\n");
    if (!mkdtemp(shm)) {
        printf("SKIP  /dev/shm을 쓸 수 없음\n");
        return;
    }
    if (stat(shm, &there) < 0 || stat(".", &here) < 0 || here.st_dev == there.st_dev) {
        printf("SKIP  /dev/shm이 백업 폴더와 같은 파일시스템\n");
        rmdir(shm);
        return;
    }

    /* 같은 파일시스템 변경을 먼저 하나 쌓아 둔다. 다른 파일시스템 변경이 막히면 이것도 못 되돌린다 */
    put("keep", "K");
    run("rm keep");

    snprintf(p, sizeof p, "%s/f", shm);
    put(p, "F");
    snprintf(line, sizeof line, "rm %s", p);
    run(line);
    CHECK(!exists(p) && undo_last() > 0 && has(p, "F"), "다른 파일시스템 rm → 복구");
    CHECK(undo_last() > 0 && has("keep", "K"), "그 앞의 변경도 이어서 되돌릴 수 있음");

    snprintf(p, sizeof p, "%s/proj", shm);
    mkdir(p, 0755);
    snprintf(q, sizeof q, "%s/proj/sub", shm);
    mkdir(q, 0755);
    snprintf(q, sizeof q, "%s/proj/sub/f", shm);
    put(q, "S");
    snprintf(line, sizeof line, "rm -rf %s", p);
    run(line);
    CHECK(!exists(p) && undo_last() > 0 && has(q, "S"),
          "다른 파일시스템 rm -rf 폴더 → 안쪽까지 복구");

    /* 덮인 b의 백업은 SAFESH_HOME 쪽, b 자리는 /dev/shm 쪽 */
    snprintf(p, sizeof p, "%s/a", shm);
    snprintf(q, sizeof q, "%s/b", shm);
    put(p, "A");
    put(q, "B");
    snprintf(line, sizeof line, "mv %s %s", p, q);
    run(line);
    CHECK(has(q, "A") && undo_last() > 0 && has(p, "A") && has(q, "B"),
          "다른 파일시스템 mv a b → a 복귀, 덮인 b 복구");

    /* 현재 폴더 → /dev/shm 으로 옮긴 것 */
    put("m", "M");
    snprintf(q, sizeof q, "%s/m", shm);
    snprintf(line, sizeof line, "mv m %s", q);
    run(line);
    CHECK(!exists("m") && undo_last() > 0 && has("m", "M") && !exists(q),
          "파일시스템을 넘는 mv → 되돌리기");

    /* 심볼릭 링크는 다른 파일시스템으로 하드링크도, 내용 복사도 안 된다 → 링크를 새로 만든다 */
    snprintf(p, sizeof p, "%s/ln", shm);
    if (symlink("some/target", p) == 0) {
        snprintf(line, sizeof line, "rm %s", p);
        run(line);
        n = -1;
        if (!exists(p) && undo_last() > 0)
            n = readlink(p, to, sizeof to - 1);
        if (n >= 0)
            to[n] = '\0';
        CHECK(n >= 0 && strcmp(to, "some/target") == 0, "다른 파일시스템 심볼릭 링크 rm → 복구");
    }

    snprintf(p, sizeof p, "%s/half", shm);
    if (geteuid() != 0)
        partial_rm(p, "다른 파일시스템에서 일부만 지운 rm -rf → 지워진 것만 복구");
    name_taken(shm, "다른 파일시스템: ");
    move_taken(shm, "다른 파일시스템: ");

    CHECK(undo_last() == 0, "더 되돌릴 것 없음 → 0");
    snprintf(cmd, sizeof cmd, "rm -rf %s", shm);
    if (system(cmd) != 0)
        fprintf(stderr, "임시 폴더 정리 실패: %s\n", shm);
}

int main(void)
{
    char dir[] = "/tmp/test_undo_XXXXXX", home[600], cmd[700];

    if (!mkdtemp(dir) || chdir(dir) < 0) {
        perror("임시 폴더");
        return 1;
    }
    snprintf(home, sizeof home, "%s/.safesh", dir);
    setenv("SAFESH_HOME", home, 1);

    test_plan();
    test_roundtrip();
    test_failed_target();
    test_cross_device();

    printf("\n%d PASS, %d FAIL\n", pass, fail);
    if (chdir("/") == 0) {
        snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
        if (system(cmd) != 0)
            fprintf(stderr, "임시 폴더 정리 실패: %s\n", dir);
    }
    return fail ? 1 : 0;
}
