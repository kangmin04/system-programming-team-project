/*
 * isolate.c — 격리 실행 
 *
 * ===========================================================================
 * 무엇을 하나
 *
 *   safesh> 격리 rm a.txt
 *
 *   진짜 폴더 (아래층, lower)   a.txt  b.txt         ← 읽기만 한다. 절대 안 바뀐다
 *   필름      (위층,  upper)    a.txt(지웠음 표시)    ← 변경은 전부 여기에
 *   rm이 보는 폴더 (merged)     b.txt                ← 두 층을 겹쳐 본 모습
 *
 *   rm 입장에서는 a.txt가 진짜로 지워졌다. 하지만 셸과 다른 터미널은 필름을 본 적이 없어서
 *   ls를 치면 a.txt가 그대로 있다.
 *
 * ===========================================================================
 * 필름을 "이 명령에게만" 덮는 방법: mount namespace
 *
 *   마운트 목록(어느 폴더에 어떤 파일시스템이 붙어 있나)은 원래 시스템 전체가 하나를 같이 쓴다.
 *   unshare(CLONE_NEWNS)를 부른 프로세스는 그 목록의 사본을 갖게 되고, 그 뒤로 하는 mount는
 *   사본에만 적힌다. 그래서 fork 뒤 exec 전의 자식에서 부르면 그 명령만 필름을 본다.
 *
 *   mount는 원래 root만 할 수 있다. 그래서 user namespace(CLONE_NEWUSER)를 같이 만든다.
 *   그 안에서 프로세스는 "자기 namespace 안에서만 통하는 관리자 권한"을 잠깐 얻는다.
 *   exec 하는 순간 그 권한은 사라지고, 명령은 평소의 내 uid로 돈다.
 *
 *   Ubuntu 24.04는 AppArmor로 일반 프로그램의 user namespace를 막아 둔다.
 *   tools/apparmor/safesh 프로필을 한 번 설치해야 한다 (tools/install-apparmor.sh).
 * ===========================================================================
 */
#define _GNU_SOURCE /* unshare, CLONE_NEWUSER, CLONE_NEWNS */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h> /* makedev */
#include <sys/xattr.h>
#include <unistd.h>

#include "isolate.h"
#include "ui.h"
#include "undo.h"

/* 지금 진행 중인 격리 한 건. 셸이 isolate_begin에서 채우고,
 * fork로 복사된 자식이 isolate_enter에서 읽는다. 한 번에 하나만 돈다. */
static struct {
    int active;
    char cwd[PATH_MAX];   /* 필름을 덮을 폴더 = 명령을 친 현재 폴더 */
    char root[PATH_MAX];  /* /var/tmp/safesh-1000/iso-AbC123 */
    char upper[PATH_MAX]; /* root/upper */
    char work[PATH_MAX];  /* root/work */
} S;

/* ---------------------------------------------------------------------------
 * 셸 쪽: 준비
 * ------------------------------------------------------------------------- */

int isolate_strip(Pipeline *pl)
{
    Cmd *c = &pl->cmds[0];

    if (!c->argv[0] || strcmp(c->argv[0], "격리") != 0)
        return 0;
    /* {"격리", "rm", "a.txt", NULL} → {"rm", "a.txt", NULL} */
    memmove(&c->argv[0], &c->argv[1], (MAX_ARGS - 1) * sizeof c->argv[0]);
    c->argv[MAX_ARGS - 1] = NULL;
    return 1;
}

/* a와 b를 "a/b"로 잇는다. a가 ""이면 b만. 버퍼를 넘치면 -1 (errno = ENAMETOOLONG) */
static int join(char *out, size_t cap, const char *a, const char *b)
{
    int n = *a ? snprintf(out, cap, "%s/%s", a, b) : snprintf(out, cap, "%s", b);

    if (n < 0 || (size_t)n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

/* a가 b 자신이거나 b 안에 있으면 1.  ("/home/k/p", "/home/k") → 1, ("/home/kk", "/home/k") → 0 */
static int inside(const char *a, const char *b)
{
    size_t n = strlen(b);

    if (strcmp(b, "/") == 0)
        return 1;
    return strncmp(a, b, n) == 0 && (a[n] == '/' || a[n] == '\0');
}

/* 임시 층을 모아 둘 폴더를 만들고, 정말 내 것인지 확인한다.
 * /var/tmp는 누구나 쓸 수 있어서 다른 사용자가 같은 이름을 먼저 만들어 둘 수 있기 때문이다. */
static int make_base(char *out, size_t cap)
{
    const char *env = getenv("SAFESH_ISO_DIR");
    struct stat st;

    if (env && *env)
        snprintf(out, cap, "%s", env);
    else
        snprintf(out, cap, "/var/tmp/safesh-%u", (unsigned)getuid());

    if (mkdir(out, 0700) < 0 && errno != EEXIST) {
        fprintf(stderr, "safesh: 격리: %s: %s\n", out, strerror(errno));
        return -1;
    }
    /* stat이 아니라 lstat: 심볼릭 링크면 따라가지 않고 링크 자체를 본다 */
    if (lstat(out, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
        (st.st_mode & 077) != 0) {
        fprintf(stderr, "safesh: 격리: %s가 내 전용 폴더가 아니라서 쓸 수 없어요\n", out);
        return -1;
    }
    return 0;
}

int isolate_begin(void)
{
    char base[PATH_MAX];

    S.active = 0;
    if (!getcwd(S.cwd, sizeof S.cwd)) {
        perror("safesh: 격리: getcwd");
        return -1;
    }
    if (make_base(base, sizeof base) < 0)
        return -1;

    /* 위층이 아래층 안에 있으면 overlayfs가 마운트를 거부한다 (예: 현재 폴더가 /) */
    if (inside(base, S.cwd)) {
        fprintf(stderr,
                "safesh: 격리: 이 폴더(%s)에서는 격리할 수 없어요. 하위 폴더로 cd 해 주세요\n",
                S.cwd);
        return -1;
    }

    /* mkdtemp는 XXXXXX를 겹치지 않는 글자로 바꿔서 폴더를 만든다 */
    if (join(S.root, sizeof S.root, base, "iso-XXXXXX") < 0 || !mkdtemp(S.root)) {
        perror("safesh: 격리: mkdtemp");
        return -1;
    }
    if (join(S.upper, sizeof S.upper, S.root, "upper") < 0 ||
        join(S.work, sizeof S.work, S.root, "work") < 0 || mkdir(S.upper, 0700) < 0 ||
        mkdir(S.work, 0700) < 0) {
        perror("safesh: 격리: mkdir");
        return -1;
    }
    S.active = 1;
    return 0;
}

/* ---------------------------------------------------------------------------
 * 자식 쪽: 필름 위로 올라가기
 * ------------------------------------------------------------------------- */

/* /proc/self/uid_map 같은 커널 설정 파일에 한 줄 쓴다 */
static int write_file(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY);
    ssize_t n;

    if (fd < 0)
        return -1;
    n = write(fd, text, strlen(text));
    close(fd);
    return n == (ssize_t)strlen(text) ? 0 : -1;
}

static int fail(const char *what)
{
    fprintf(stderr, "safesh: 격리 준비 실패: %s: %s\n", what, strerror(errno));
    return -1;
}

int isolate_enter(void)
{
    uid_t uid = getuid(); /* unshare 전에 읽어 둔다. 바깥 기준의 진짜 번호 */
    gid_t gid = getgid();
    char map[64];
    char opts[3 * PATH_MAX + 64];

    if (!S.active) {
        errno = EINVAL;
        return fail("isolate_begin을 먼저 불러야 해요");
    }

    /* 1) 새 user namespace + 새 mount namespace. 이 순간부터 이 프로세스만 따로 논다 */
    if (unshare(CLONE_NEWUSER | CLONE_NEWNS) < 0)
        return fail("unshare");

    /* 2) 안쪽 uid/gid를 바깥의 내 번호와 똑같이 잇는다 ("안쪽 1000번 = 바깥 1000번, 1개").
     *    이걸 안 하면 안에서 만든 파일의 주인을 정할 수 없어서 쓰기가 전부 실패한다.
     *    gid_map을 쓰려면 먼저 setgroups를 막아야 한다 (커널 규칙). */
    snprintf(map, sizeof map, "%u %u 1", (unsigned)uid, (unsigned)uid);
    if (write_file("/proc/self/uid_map", map) < 0) {
        if (errno == EPERM)
            fprintf(stderr, "safesh: 격리: AppArmor가 막았어요. tools/install-apparmor.sh를 한 번 "
                            "실행해 주세요\n");
        return fail("uid_map");
    }
    if (write_file("/proc/self/setgroups", "deny") < 0)
        return fail("setgroups");
    snprintf(map, sizeof map, "%u %u 1", (unsigned)gid, (unsigned)gid);
    if (write_file("/proc/self/gid_map", map) < 0)
        return fail("gid_map");

    /* 3) 지금부터의 마운트가 바깥으로 새지 않게 전부 private으로.
     *    Ubuntu는 마운트를 기본으로 shared(서로 전파)로 두기 때문에 꼭 필요하다. */
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) < 0)
        return fail("mount private");

    /* 4) 현재 폴더 위에 필름을 덮는다. 아래층 = 현재 폴더 자신.
     *    userxattr: user namespace 안에서는 overlay가 표시(xattr)를 user.overlay.* 이름으로 남긴다 */
    snprintf(opts, sizeof opts, "lowerdir=%s,upperdir=%s,workdir=%s,userxattr", S.cwd, S.upper,
             S.work);
    if (mount("overlay", S.cwd, "overlay", 0, opts) < 0)
        return fail("mount overlay");

    /* 5) 프로세스의 현재 폴더는 덮기 전의 폴더(필름 밑)를 붙잡고 있다.
     *    같은 경로로 다시 들어가야 필름 위의 폴더를 본다. */
    if (chdir(S.cwd) < 0)
        return fail("chdir");
    return 0;
}

/* ---------------------------------------------------------------------------
 * 셸 쪽: 마무리 — 위층 훑기 → 바뀐 목록 보여 주기 → 반영 또는 버림
 *
 *   위층(upper)에 남은 것                 뜻             반영할 때
 *   문자 장치 0/0 (whiteout)              지움           진짜 파일을 지운다
 *   진짜 폴더에 없는 이름                 새로 생김      위층에서 복사한다
 *   양쪽 다 보통 파일                     내용 바뀜      내용을 덮어쓴다
 *   양쪽 다 폴더                          안쪽이 바뀜    안으로 내려가 같은 방식
 *   그 밖: 종류가 바뀜(파일 → 폴더), 심볼릭 링크,
 *          opaque 폴더(지웠다가 다시 만든 폴더)
 *                                         통째로 바뀜    지운 뒤 복사한다 (지움 + 새로 생김)
 *
 *   예) 격리 sh -c "rm a.txt; echo hi > n.txt"
 *       upper/a.txt  문자 장치 0/0  → 지움 a.txt
 *       upper/n.txt  보통 파일      → 새로 생김 n.txt
 *
 *   반영은 되돌리기 엔진(undo.h)을 거친다. 바뀐 목록을 UndoPlan으로 만들어 백업한 뒤
 *   진짜 폴더를 고치므로, 반영한 뒤에도 '되돌리기'가 되고 F2 타임라인에도 나온다.
 * ------------------------------------------------------------------------- */

/* 바뀐 것 하나. rel은 현재 폴더 기준 경로 ("sub/a.txt") */
typedef struct {
    int kind; /* CH_DEL, CH_NEW, CH_MOD (undo.h) */
    char rel[UNDO_PATH];
} IsoChange;

static IsoChange *L; /* 바뀐 목록. 위층을 훑으며 늘린다 */
static int Ln, Lcap;

static int add_change(int kind, const char *rel)
{
    if (Ln == Lcap) {
        int cap = Lcap ? Lcap * 2 : 64;
        IsoChange *p = realloc(L, cap * sizeof *L);

        if (!p)
            return -1;
        L = p;
        Lcap = cap;
    }
    L[Ln].kind = kind;
    if (join(L[Ln].rel, sizeof L[Ln].rel, "", rel) < 0)
        return -1;
    Ln++;
    return 0;
}

/* overlayfs가 "아래층의 이 이름은 지워졌음"을 남기는 방법: 장치 번호 0/0인 문자 장치 */
static int is_whiteout(const struct stat *st)
{
    return S_ISCHR(st->st_mode) && st->st_rdev == makedev(0, 0);
}

/* 지웠다가 같은 이름으로 다시 만든 폴더. 아래층의 안쪽을 통째로 가린다.
 * userxattr로 마운트해서 표시 이름이 trusted.가 아니라 user.overlay.opaque다 */
static int is_opaque(const char *p)
{
    char v = 0;

    return lgetxattr(p, "user.overlay.opaque", &v, 1) == 1 && v == 'y';
}

/* 위층의 rel 폴더 안을 훑어 바뀐 목록(L)에 더한다. rel ""은 맨 위 */
static int scan_dir(const char *rel)
{
    char dir[PATH_MAX], sub[UNDO_PATH], up[PATH_MAX], low[PATH_MAX];
    struct stat us, ls;
    struct dirent *e;
    DIR *d;
    int ret = 0, have;

    if (join(dir, sizeof dir, S.upper, rel) < 0 || !(d = opendir(dir)))
        return -1;
    while (ret == 0 && (e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if (join(sub, sizeof sub, rel, e->d_name) < 0 || join(up, sizeof up, S.upper, sub) < 0 ||
            join(low, sizeof low, S.cwd, sub) < 0 || lstat(up, &us) < 0) {
            ret = -1;
            break;
        }
        have = lstat(low, &ls) == 0; /* 진짜 폴더에 있나 */
        if (!have && errno != ENOENT)
            ret = -1;
        else if (!have)
            ret = is_whiteout(&us) ? 0 : add_change(CH_NEW, sub);
        else if (is_whiteout(&us))
            ret = add_change(CH_DEL, sub);
        else if (S_ISDIR(us.st_mode) && S_ISDIR(ls.st_mode) && !is_opaque(up))
            ret = scan_dir(sub);
        else if (S_ISREG(us.st_mode) && S_ISREG(ls.st_mode))
            ret = add_change(CH_MOD, sub);
        else if ((ret = add_change(CH_DEL, sub)) == 0)
            ret = add_change(CH_NEW, sub);
    }
    closedir(d);
    return ret;
}

/* 이름순. 같은 이름이면 지움(CH_DEL)이 새로 생김(CH_NEW)보다 앞 → 반영할 때 지운 뒤 복사한다 */
static int by_name(const void *a, const void *b)
{
    const IsoChange *x = a, *y = b;
    int c = strcmp(x->rel, y->rel);

    return c ? c : x->kind - y->kind;
}

/* L[i]가 "지움 + 새로 생김" 짝(통째로 바뀜)의 앞쪽이면 1 */
static int is_replace(int i)
{
    return L[i].kind == CH_DEL && i + 1 < Ln && L[i + 1].kind == CH_NEW &&
           strcmp(L[i].rel, L[i + 1].rel) == 0;
}

/* root/rel이 폴더면 1 */
static int is_dir_at(const char *root, const char *rel)
{
    char p[PATH_MAX];
    struct stat st;

    return join(p, sizeof p, root, rel) == 0 && lstat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

#define SHOW_MAX 20 /* 목록은 이만큼만 보여 주고 나머지는 개수만 */

/* 화면에 보이는 줄 수. 통째로 바뀜 짝은 한 줄 */
static int count_shown(void)
{
    int n = 0;

    for (int i = 0; i < Ln; i++, n++)
        if (is_replace(i))
            i++;
    return n;
}

static void show_changes(void)
{
    int n = 0;

    fprintf(stderr, "  격리 결과: 바뀐 것 %d개 (진짜 폴더는 아직 그대로예요)\n", count_shown());
    for (int i = 0; i < Ln; i++, n++) {
        const char *what;
        int dir;

        /* 글자 폭을 맞춘 이름표 (한글 한 글자 = 2칸) */
        if (is_replace(i))
            what = "~ 통째로 바뀜";
        else if (L[i].kind == CH_DEL)
            what = "- 지움       ";
        else if (L[i].kind == CH_NEW)
            what = "+ 새로 생김  ";
        else
            what = "~ 내용 바뀜  ";
        /* 지움은 진짜 폴더 쪽, 나머지는 위층 쪽이 지금 모습 */
        dir = L[i].kind == CH_DEL && !is_replace(i) ? is_dir_at(S.cwd, L[i].rel)
                                                    : is_dir_at(S.upper, L[i].rel);
        if (n < SHOW_MAX)
            fprintf(stderr, "    %s  %s%s\n", what, L[i].rel, dir ? "/" : "");
        if (is_replace(i))
            i++;
    }
    if (n > SHOW_MAX)
        fprintf(stderr, "    … 그 밖에 %d개\n", n - SHOW_MAX);
}

/* rm -rf. 읽기 전용 폴더도 주인 권한을 켜고 비운다 (overlayfs가 만드는 work/work는 권한이 000) */
static int remove_tree(const char *p)
{
    struct stat st;

    if (lstat(p, &st) < 0)
        return errno == ENOENT ? 0 : -1;
    if (S_ISDIR(st.st_mode)) {
        char s[PATH_MAX];
        struct dirent *e;
        DIR *d;
        int ret = 0;

        if ((st.st_mode & S_IRWXU) != S_IRWXU)
            chmod(p, st.st_mode | S_IRWXU);
        if (!(d = opendir(p)))
            return -1;
        while ((e = readdir(d))) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            if (join(s, sizeof s, p, e->d_name) < 0 || remove_tree(s) < 0)
                ret = -1;
        }
        closedir(d);
        return rmdir(p) < 0 ? -1 : ret;
    }
    return unlink(p);
}

/* src 내용을 dst에 쓴다. dst가 이미 있으면 같은 파일에 내용만 바꾼다. 권한은 src와 같게 */
static int copy_file(const char *src, const char *dst)
{
    char buf[1 << 16];
    struct stat st;
    ssize_t r;
    int in, out, ret = 0;

    if ((in = open(src, O_RDONLY)) < 0)
        return -1;
    if (fstat(in, &st) < 0 || (out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) {
        close(in);
        return -1;
    }
    while (ret == 0 && (r = read(in, buf, sizeof buf)) > 0) {
        for (ssize_t off = 0; off < r;) {
            ssize_t w = write(out, buf + off, r - off);

            if (w < 0 && errno == EINTR)
                continue;
            if (w < 0) {
                ret = -1;
                break;
            }
            off += w;
        }
    }
    if (ret == 0 && r < 0)
        ret = -1;
    /* open의 권한은 umask에 깎이므로 fchmod로 정확히 맞춘다 */
    if (ret == 0 && fchmod(out, st.st_mode & 07777) < 0)
        ret = -1;
    close(in);
    if (close(out) < 0)
        ret = -1;
    return ret;
}

/* src(위층)를 dst(진짜 폴더)에 같은 모양으로 복사한다. dst는 없어야 한다 */
static int copy_tree(const char *src, const char *dst)
{
    struct stat st;

    if (lstat(src, &st) < 0)
        return -1;
    if (S_ISDIR(st.st_mode)) {
        char s[PATH_MAX], t[PATH_MAX];
        struct dirent *e;
        DIR *d;
        int ret = 0;

        if (mkdir(dst, 0700) < 0 || !(d = opendir(src)))
            return -1;
        while (ret == 0 && (e = readdir(d))) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            if (join(s, sizeof s, src, e->d_name) < 0 || join(t, sizeof t, dst, e->d_name) < 0)
                ret = -1;
            else
                ret = copy_tree(s, t);
        }
        closedir(d);
        /* 안을 다 채운 뒤 원래 권한으로 (읽기 전용 폴더 대비) */
        if (ret == 0 && chmod(dst, st.st_mode & 07777) < 0)
            ret = -1;
        return ret;
    }
    if (S_ISREG(st.st_mode))
        return copy_file(src, dst);
    if (S_ISLNK(st.st_mode)) {
        char to[PATH_MAX];
        ssize_t n = readlink(src, to, sizeof to - 1);

        if (n < 0)
            return -1;
        to[n] = '\0';
        return symlink(to, dst);
    }
    if (S_ISFIFO(st.st_mode))
        return mkfifo(dst, st.st_mode & 07777);
    if (is_whiteout(&st)) /* 새 폴더 안의 지움 표시는 가릴 것이 없다 */
        return 0;
    errno = ENOTSUP; /* 장치 파일, 소켓 */
    return -1;
}

/* 바뀐 것 하나를 진짜 폴더에 반영한다 */
static int apply_one(const IsoChange *c)
{
    char up[PATH_MAX], low[PATH_MAX];

    if (join(up, sizeof up, S.upper, c->rel) < 0 || join(low, sizeof low, S.cwd, c->rel) < 0)
        return -1;
    switch (c->kind) {
    case CH_DEL:
        return remove_tree(low);
    case CH_NEW:
        return copy_tree(up, low);
    case CH_MOD:
        return copy_file(up, low);
    }
    errno = EINVAL;
    return -1;
}

/* 바뀐 목록을 되돌리기 엔진에 넘겨 백업한다. 반환: undo_backup과 같음 */
static int backup_changes(const char *line)
{
    static UndoPlan plan; /* 약 64KB → 스택 말고 static */

    plan.n = Ln;
    plan.unsupported = 0;
    for (int i = 0; i < Ln; i++) {
        plan.items[i].kind = L[i].kind;
        plan.items[i].dest[0] = '\0';
        if (join(plan.items[i].path, sizeof plan.items[i].path, S.cwd, L[i].rel) < 0) {
            fprintf(stderr, "safesh: 격리: 경로가 너무 길어요: %s\n", L[i].rel);
            return -1;
        }
    }
    return undo_backup(&plan, line);
}

int isolate_finish(const char *line)
{
    int id = 0;

    if (!S.active)
        return 0;
    S.active = 0;

    Ln = 0;
    if (scan_dir("") < 0) {
        fprintf(stderr, "safesh: 격리: 바뀐 목록을 못 읽었어요 (%s). 임시 층은 %s 에 남겨 둘게요\n",
                strerror(errno), S.root);
        return -1;
    }

    qsort(L, Ln, sizeof *L, by_name);
    if (Ln == 0) {
        ui_msg(UI_DIM, "  (격리: 바뀐 파일이 없어요)");
    } else {
        show_changes();
        if (Ln > UNDO_MAX_CHANGES)
            ui_msg(UI_TIP, "  ⚠ 바뀐 게 %d개를 넘어서, 반영하면 되돌리기로 되돌릴 수 없어요.",
                   UNDO_MAX_CHANGES);
        if (!ui_confirm("  진짜 폴더에 반영하려면 Enter, 버리려면 다른 키를 누르세요.")) {
            ui_msg(UI_DIM, "  버렸어요. 진짜 폴더는 그대로예요.");
        } else {
            /* 백업이 안 되면 반영하지 않는다 (지킬 수 없는 변경은 만들지 않는다) */
            if (Ln <= UNDO_MAX_CHANGES && (id = backup_changes(line)) < 0) {
                fprintf(stderr, "safesh: 격리: 백업을 못 해서 반영하지 않았어요\n");
                id = -1;
            }
            for (int i = 0; id >= 0 && i < Ln; i++) {
                if (apply_one(&L[i]) == 0)
                    continue;
                fprintf(stderr, "safesh: 격리: 반영하다 멈췄어요: %s (%s)\n", L[i].rel,
                        strerror(errno));
                if (id > 0)
                    ui_msg(UI_TIP,
                           "  일부만 반영됐어요. '되돌리기'로 원래대로 돌릴 수 있어요 (변경 #%d)",
                           id);
                fprintf(stderr, "  임시 층은 %s 에 남겨 둘게요\n", S.root);
                return -1;
            }
            if (id > 0)
                ui_msg(UI_DIM, "  (반영함: 변경 #%d · '되돌리기'로 복구)", id);
            else if (id == 0)
                ui_msg(UI_DIM, "  (반영함)");
        }
    }

    if (remove_tree(S.root) < 0)
        fprintf(stderr, "safesh: 격리: 임시 층을 못 지웠어요: %s (%s)\n", S.root, strerror(errno));
    return id;
}
