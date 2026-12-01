/*
 * undo.c — F5 되돌리기
 *
 * 흐름: undo_plan(메모) → undo_backup(백업 + 저널) → [execute가 실행] → undo_last(복구)
 * 규칙: main 없음. 밖에서 부르는 건 undo.h의 3개뿐 → 나머지는 전부 static
 * 빌드: -pthread 필요 (백업 스레드)
 *
 * 지원 범위 (이 밖은 unsupported = 1 → "되돌릴 수 없어요" 경고)
 *   rm 파일, rm -r 폴더
 *   mv a b      (인자 2개, b가 폴더 아님)
 *   cp a b      (인자 2개, b가 폴더 아님, -r 없음)
 *   > 파일, >> 파일
 */
#include "undo.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BIG 4096 /* 경로·저널 한 줄 버퍼 크기 */

/* 저널에 적는 종류 이름. enum(CH_DEL, CH_MOVE, CH_NEW, CH_MOD) 순서와 같음 */
static const char *KIND_NAME[] = {"DEL", "MOVE", "NEW", "MOD"};

/* ═════════════════════ 경로 도우미 ═════════════════════ */

/* "/bin/rm" → "rm". 마지막 '/' 뒤만 */
static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    //strrchr : 문자열에서 특정 문자가 마지막으로 등장하는 위치를 찾아 그 포인터를 반환.
    return s ? s + 1 : p; // /찾고 바로 그 다음 위치를 반환함. /가 없다면 그대로 돌려줌
}

/*
 * 상대 경로 → 절대 경로. 끝의 '/'는 뗌 ("project/" → ".../project")
 * 이유: cd로 위치가 바뀐 뒤 되돌려도 같은 파일을 찾게
 * 반환: 0 성공, -1 너무 김
 */
static int to_abs(const char *p, char *out, size_t cap)
{
    char cwd[BIG];
    int n;

    if (p[0] == '/') {
        n = snprintf(out, cap, "%s", p);
    } else {
        if (!getcwd(cwd, sizeof cwd))
            return -1;
        n = snprintf(out, cap, "%s/%s", cwd, p); // 현재위치/p
    }
    if (n < 0 || (size_t)n >= cap)
        return -1;
    while (n > 1 && out[n - 1] == '/')
        out[--n] = '\0';
    return 0;
}

/* 있고 폴더면 1 */
static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ═════════════════════ ① 영향 분석 (메모만, 파일은 안 건드림) ═════════════════════ */

/*
 * 메모장(plan)에 한 줄 추가. dest는 MOVE일 때만, 나머지는 NULL
 * 반환: 0 성공, -1 꽉 참 (64개 넘음)
 */
static int add(UndoPlan *plan, int kind, const char *path, const char *dest)
{
    Change *c;

    if (plan->n >= UNDO_MAX_CHANGES)
        return -1;
    c = &plan->items[plan->n];
    c->dest[0] = '\0';

    /* 탭·줄바꿈 든 이름 → 저널 칸이 밀려서 깨짐 → 지키지 않음
     * 경로가 너무 김, "/" 통째 삭제 → 마찬가지로 지키지 않음 */
    // strpbrk : 대상 문자열에서 지정한 문자 집합에 속하는 첫 번째 문자의 위치(포인터) 를 찾음
    if (strpbrk(path, "\t\n") || (dest && strpbrk(dest, "\t\n")) ||
        to_abs(path, c->path, UNDO_PATH) < 0 || (dest && to_abs(dest, c->dest, UNDO_PATH) < 0) ||
        strcmp(c->path, "/") == 0) {
        plan->unsupported = 1;
        return 0;
    }
    c->kind = kind;
    plan->n++;
    return 0;
}

/*
 * argv[1..] → 옵션 / 파일 이름(ops)으로 나눔
 *   '-'로 시작 → 옵션 ("-" 혼자는 파일 이름)
 *   "--" 뒤    → 전부 파일 이름 (rm -- -x → "-x"라는 파일)
 *   allowed에 없는 옵션, 긴 옵션(--xxx) → -1 (해석 못 함 → 되돌릴 수 없음)
 *   rec: r, R, d 중 하나라도 있으면 1 (rm이 폴더도 지움)
 */
static int split_args(char *const argv[], const char *allowed, const char *ops[], int *nops,
                      int *rec)
{
    int end_opts = 0; // --만났는지 체크하는 플래그

    *nops = 0;
    *rec = 0;
    for (int i = 1; argv[i]; i++) {
        const char *a = argv[i];
        if (!end_opts && strcmp(a, "--") == 0) {
            end_opts = 1;
            continue;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0') {
            if (a[1] == '-')
                return -1;
            for (const char *p = a + 1; *p; p++) {
                if (!strchr(allowed, *p))
                    return -1;
                if (strchr("rRd", *p))
                    *rec = 1;
            }
            continue;
        }
        ops[(*nops)++] = a;
    }
    return 0;
}

/*
 * rm a b c → 파일마다 "지움" (CH_DEL 메모 남김)
 *   없는 파일       → 건너뜀 (rm이 지울 게 없음)
 *   -r 없는 폴더    → 건너뜀 (rm이 실패함)
 */
static int plan_rm(UndoPlan *plan, const char *ops[], int n, int rec)
{
    struct stat st;

    for (int i = 0; i < n; i++) {
        if (lstat(ops[i], &st) < 0) // 파일 없는 경우 -> rm 어차피 실패
            continue;
        if (S_ISDIR(st.st_mode) && !rec) // dir인데 -r 없음 -> 어차피 실패
            continue;
        if (add(plan, CH_DEL, ops[i], NULL) < 0) //
            return -1;
    }
    return 0;
}

/*
 * mv a b → "a를 b로 옮김"
 *   인자 2개 아님 (mv a b c 폴더) → 지원 X
 *   b가 폴더 (mv a 폴더/)        → 실제 도착이 폴더/a → 지원 X
 *   a 없음                       → mv가 실패함 → 메모 없음
 */
static int plan_mv(UndoPlan *plan, const char *ops[], int n)
{
    struct stat st;

    if (n < 2)
        return 0;
    if (n > 2 || is_dir(ops[1])) {
        plan->unsupported =
            1; // 인자 3개 이상 OR 폴더인 경우 -> unsupported 1로.  TODO. 추후 fix 예정
        return 0;
    }
    if (lstat(ops[0], &st) < 0)
        return 0;
    return add(plan, CH_MOVE, ops[0], ops[1]);
}

/*
 * cp a b → b가 있으면 "내용 바뀜", 없으면 "새로 생김"
 *   인자 2개 아님, b가 폴더 → 지원 X
 *   a 없음, a가 폴더(-r 없음) → cp가 실패함 → 메모 없음
 *   b를 stat조차 못 함 (권한 없는 폴더 안, 경로 중간이 파일) → cp도 못 만듦 → 메모 없음
 */
static int plan_cp(UndoPlan *plan, const char *ops[], int n)
{
    struct stat st;

    if (n < 2)
        return 0;
    if (n > 2 || is_dir(ops[1])) {
        plan->unsupported = 1;
        return 0;
    }
    if (stat(ops[0], &st) < 0 || S_ISDIR(st.st_mode))
        return 0;
    if (lstat(ops[1], &st) == 0)
        return add(plan, CH_MOD, ops[1], NULL);                   // b 존재하면 CH_MOD
    return errno == ENOENT ? add(plan, CH_NEW, ops[1], NULL) : 0; // b 없으면 CH_NEW
}

/*
 * > 파일, >> 파일 → 있으면 "내용 바뀜", 없으면 "새로 생김"
 *   >>도 내용이 바뀌는 거라 > 와 같게 처리
 *   /dev/null, 폴더 같은 일반 파일 아닌 것 → 지킬 내용 없음 → 건너뜀
 *   stat조차 못 함 (권한 없는 폴더 안, 경로 중간이 파일) → 셸도 못 만듦 → 건너뜀
 *     "새로 생김"으로 적으면 되돌릴 때 같은 이유로 실패해서, 그 앞의 변경까지 못 되돌린다
 */
static int plan_redirect(UndoPlan *plan, const char *out)
{
    struct stat st;

    if (stat(out, &st) < 0)
        return errno == ENOENT ? add(plan, CH_NEW, out, NULL) : 0; // 파일 없으면 CH_NEW
    if (!S_ISREG(st.st_mode)) // 일반 파일 아니면 건너뜀.
        return 0;
    return add(plan, CH_MOD, out, NULL);
}

/*
 * Pipeline의 명령마다 (A) 리다이렉션, (B) 명령 이름 순서로 검사
 *   (A)(B)는 따로 → 한 명령이 둘 다 가질 수 있음 (rm a > log)
 *   파이프면 명령 여러 개 → 전부 훑음
 */
int undo_plan(const Pipeline *pl, UndoPlan *plan)
{
    plan->n = 0;
    plan->unsupported = 0;

    for (int i = 0; i < pl->n; i++) { // 적은 메모 개수만큼 iterate
        const Cmd *c = &pl->cmds[i];
        const char *ops[MAX_ARGS];
        int nops, rec, r = 0;

        /* (A) 리다이렉션 */
        if (c->out && plan_redirect(plan, c->out) < 0) // c->out 존재하면 바로 plan_redirect
            return -1;

        /* (B) 명령 이름 */
        if (!c->argv[0])
            continue;
        const char *name = base_name(c->argv[0]); //가장 끝 / 다음 명령어

        if (strcmp(name, "sudo") == 0) {
            plan->unsupported = 1; /* 권한 밖 파일 → 백업 못 함 */
            continue;
        }

        /* 허용 옵션 밖 → split_args가 -1 → 지원 X
         *   mv: -n(덮어쓰기 안 함), -t(목적지 먼저) → 해석이 달라져서 뺌
         *   cp: -r, -a(폴더 복사) → 뺌 */
        if (strcmp(name, "rm") == 0) {
            if (split_args(c->argv, "rRfivd", ops, &nops, &rec) < 0)
                plan->unsupported = 1;
            else
                r = plan_rm(plan, ops, nops, rec);
        } else if (strcmp(name, "mv") == 0) {
            if (split_args(c->argv, "fiv", ops, &nops, &rec) < 0)
                plan->unsupported = 1;
            else
                r = plan_mv(plan, ops, nops);
        } else if (strcmp(name, "cp") == 0) {
            if (split_args(c->argv, "fipv", ops, &nops, &rec) < 0)
                plan->unsupported = 1;
            else
                r = plan_cp(plan, ops, nops);
        }
        if (r < 0)
            return -1;
    }
    return 0;
}

/* ═════════════════════ 파일 도우미 ═════════════════════ */

/*
 * src 내용 → dst에 통째로 복사
 *   dst가 이미 있으면 그 파일에 덮어씀 (O_TRUNC) → 권한·inode 유지
 *   write가 덜 쓰고 돌아올 수 있음 → off로 이어서 씀
 */
static int copy_file(const char *src, const char *dst)
{
    char buf[BIG];
    struct stat st;
    ssize_t r;
    int in, out, ret = 0;

    if ((in = open(src, O_RDONLY)) < 0)
        return -1;
    if (fstat(in, &st) <
            0 || // fstat : 열린 파일 디스크립터(fd)가 가리키는 파일의 상태 정보를 struct stat 구조체에 저장
        (out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777)) < 0) {
        close(in);
        return -1;
    }
    while ((r = read(in, buf, sizeof buf)) > 0) {
        for (ssize_t off = 0; off < r;) {
            ssize_t w = write(out, buf + off, r - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                ret = -1;
                goto done;
            }
            off += w;
        }
    }
    if (r < 0)
        ret = -1;
done:
    close(in);
    if (close(out) < 0)
        ret = -1;
    return ret;
}

/*
 * src → dst에 같은 구조로 백업 (rm 용. 되돌릴 때 rename이 안 되면 move_tree도 씀)
 *   폴더 → mkdir 후 안으로 내려감 (재귀)
 *   파일 → link() 하드링크 = 이름표 하나 더 붙이기 → 빠르고 공간 거의 0
 *          link 실패 (다른 파티션, 권한) → 복사로 대신
 *   심볼릭 링크 → link 실패하면 같은 곳을 가리키는 링크를 새로 만듦
 */
static int save_tree(const char *src, const char *dst)
{
    struct stat st;

    if (lstat(src, &st) < 0)
        return -1;

    if (S_ISDIR(st.st_mode)) { //폴더면 ...
        DIR *d;
        struct dirent *e;
        char s[BIG], t[BIG];
        int ret = 0;

        if (mkdir(dst, 0700) < 0 || !(d = opendir(src)))
            return -1;
        while ((e = readdir(d))) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            snprintf(s, sizeof s, "%s/%s", src, e->d_name);
            snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
            if (save_tree(s, t) < 0) { // recursive
                ret = -1;
                break;
            }
        }
        closedir(d);
        chmod(dst, st.st_mode & 07777); /* 안을 다 채운 뒤 원래 권한으로 (읽기 전용 폴더 대비) */
        return ret;
    }
    if (link(src, dst) == 0)
        return 0;
    if (S_ISLNK(st.st_mode)) {
        char to[BIG];
        ssize_t n = readlink(src, to, sizeof to - 1);

        if (n < 0)
            return -1;
        to[n] = '\0';
        return symlink(to, dst);
    }
    return S_ISREG(st.st_mode) ? copy_file(src, dst) : -1;
}

/* rm -rf 와 같음. 없으면 성공 취급
 *   읽기 전용 폴더 → 먼저 주인 권한(rwx)을 켜고 비움
 *     save_tree가 원래 권한을 그대로 옮겨서 백업에도 읽기 전용 폴더가 생긴다
 *     지우는 건 safesh가 만든 백업이나 반쯤 만든 복구본뿐이라 권한을 바꿔도 된다 */
static int rm_tree(const char *p)
{
    struct stat st;

    if (lstat(p, &st) < 0)
        return errno == ENOENT ? 0 : -1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d;
        struct dirent *e;
        char s[BIG];

        if ((st.st_mode & S_IRWXU) != S_IRWXU)
            chmod(p, st.st_mode | S_IRWXU);
        if (!(d = opendir(p)))
            return -1;
        while ((e = readdir(d))) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            snprintf(s, sizeof s, "%s/%s", p, e->d_name);
            rm_tree(s);
        }
        closedir(d);
        return rmdir(p);
    }
    return unlink(p);
}

/*
 * src를 dst로 옮김 (되돌리기용). 기본은 rename
 *   다른 파일시스템이라 rename 실패 (EXDEV) → 복사한 뒤 원본 삭제 (mv 명령과 같은 방법)
 *     예) /mnt/hgfs, USB, /dev/shm 의 파일 ↔ ~/.safesh 의 백업
 *   복사가 중간에 실패 → 반쯤 만든 dst를 지우고 -1
 *     dst를 남기면 다음 되돌리기가 "이미 있음"으로 보고 건너뛰어 버린다. src(백업)는 그대로 둠
 *   부르는 쪽은 dst가 없을 때만 부른다
 */
static int move_tree(const char *src, const char *dst)
{
    int e;

    if (rename(src, dst) == 0)
        return 0;
    if (errno != EXDEV)
        return -1;
    if (save_tree(src, dst) == 0)
        return rm_tree(src);
    e = errno; /* rm_tree가 errno를 바꾸므로 원래 실패 원인을 지켜 둠 */
    rm_tree(dst);
    errno = e;
    return -1;
}

/*
 * 백업 a와 지금 자리에 있는 b가 같은 것인가 (= b가 안 지워진 원본인가)
 *   같은 inode → 하드링크 백업이므로 b가 바로 그 원본 (rm -i에서 n, rm이 못 지운 파일)
 *   다른 파일시스템이면 백업이 복사본이라 inode가 다름 → 내용으로 비교
 *     일반 파일: 크기와 바이트가 모두 같음 / 심볼릭 링크: 가리키는 곳이 같음
 * 반환: 1 같음, 0 다름 (읽다 실패해도 0 → 원본을 따로 살리는 쪽이 안전)
 */
static int same_entry(const char *a, const char *b, const struct stat *sa, const struct stat *sb)
{
    char x[BIG], y[BIG];
    ssize_t n, m;
    int fa, fb, same = 1;

    if (sa->st_dev == sb->st_dev && sa->st_ino == sb->st_ino)
        return 1;
    if (S_ISLNK(sa->st_mode) && S_ISLNK(sb->st_mode)) {
        n = readlink(a, x, sizeof x);
        m = readlink(b, y, sizeof y);
        return n >= 0 && n == m && memcmp(x, y, n) == 0;
    }
    if (!S_ISREG(sa->st_mode) || !S_ISREG(sb->st_mode) || sa->st_size != sb->st_size)
        return 0;
    if ((fa = open(a, O_RDONLY)) < 0)
        return 0;
    if ((fb = open(b, O_RDONLY)) < 0) {
        close(fa);
        return 0;
    }
    while (same) {
        n = read(fa, x, sizeof x);
        if (n <= 0) {
            same = (n == 0); /* 끝까지 같았음 (크기가 같으니 b도 같이 끝남) */
            break;
        }
        for (ssize_t off = 0; off < n && same; off += m) {
            m = read(fb, y + off, n - off);
            same = m > 0 && memcmp(x + off, y + off, m) == 0;
        }
    }
    close(fa);
    close(fb);
    return same;
}

/*
 * 원래 자리를 다른 파일이 차지했을 때 백업 src를 옆 이름으로 살림
 *   dst = .../c → .../c.되돌리기-<번호>  (이미 있으면 .../c.되돌리기-<번호>-2, -3 ...)
 *   새 파일은 그대로 두고, 무엇을 어디로 살렸는지 알림
 */
static int restore_aside(const char *src, const char *dst, int id)
{
    char side[BIG];
    struct stat st;

    for (int k = 1; k < 100; k++) {
        if (k == 1)
            snprintf(side, sizeof side, "%s.되돌리기-%d", dst, id);
        else
            snprintf(side, sizeof side, "%s.되돌리기-%d-%d", dst, id, k);
        if (lstat(side, &st) == 0)
            continue;
        if (move_tree(src, side) < 0)
            return -1;
        fprintf(stderr, "safesh: '%s' 자리에 다른 파일이 있어서 원래 것을 '%s'(으)로 살렸어요\n",
                dst, side);
        return 0;
    }
    errno = EEXIST;
    return -1;
}

/*
 * 백업 src를 이미 있는 dst에 합침 (rm 되돌리기용)
 *   rm -rf가 일부만 지우고 실패한 경우를 위해 있음
 *     예) rm -rf p 가 읽기 전용 폴더 p/ro 에서 막힘 → p/a는 지워졌고 p, p/ro/f는 남음
 *         p가 있다고 통째로 건너뛰면 p/a는 못 살리고, 백업은 되돌리기 끝에 지워져 버린다
 *   dst 없음 → move_tree로 통째로 옮김
 *   둘 다 폴더 → 안으로 내려가 항목마다 같은 방식
 *   그 밖 (dst에 이미 무언가 있음)
 *     원본이 남아 있음 (rm -i에서 n, rm이 못 지움) → 건너뜀
 *     다른 것이 있음 (지운 뒤 같은 이름으로 새로 만듦) → 덮지 않고, 원본을 옆 이름으로 살림
 *       그냥 건너뛰면 되돌리기 끝에 백업 폴더가 지워져서 원본이 영영 사라진다
 *   src 없음 → 지난번 되돌리기에서 이미 옮김 → 성공 취급
 *   하나가 실패해도 나머지는 계속 → 다시 되돌리면 빠진 것만 마저 옮김
 * id: 변경 번호 (옆 이름에 붙임)
 */
static int merge_tree(const char *src, const char *dst, int id)
{
    struct stat s, d;
    DIR *dp;
    struct dirent *e;
    char a[BIG], b[BIG];
    int ret = 0, err = 0;

    if (lstat(dst, &d) < 0)
        return errno == ENOENT ? move_tree(src, dst) : -1;
    if (lstat(src, &s) < 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(s.st_mode) || !S_ISDIR(d.st_mode))
        return same_entry(src, dst, &s, &d) ? 0 : restore_aside(src, dst, id);
    if (!(dp = opendir(src)))
        return -1;
    while ((e = readdir(dp))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        snprintf(a, sizeof a, "%s/%s", src, e->d_name);
        snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
        if (merge_tree(a, b, id) < 0 && ret == 0) {
            ret = -1;
            err = errno; /* 처음 실패한 원인을 남김 */
        }
    }
    closedir(dp);
    errno = err;
    return ret;
}

/*
 * mv a b 되돌리기 (a = c->path, b = c->dest, bk = mv가 덮어쓴 원래 b의 백업. b가 없었으면 bk도 없음)
 *   1) b에 있는 것(= 옮겨 간 a)을 a로 되돌림
 *        a 자리가 비었음 → 그대로 옮김
 *        a 자리에 무언가 있음
 *          b가 아직 원래 b (bk와 같음) → mv가 안 일어남 (mv -i에서 n, mv 실패) → 할 일 없음
 *          b가 원래 b가 아님 → mv 뒤에 같은 이름 a를 새로 만듦
 *            → 새 a는 두고, 옮겨 간 a를 옆 이름으로 살림 (b 자리를 비워야 원래 b를 살릴 수 있음)
 *            그냥 건너뛰면 원래 b를 못 살리고, 되돌리기 끝에 백업이 지워져 영영 사라진다
 *          bk 없음 → mv가 안 일어났는지 새로 만든 건지 모름. 잃을 것이 없으니 그대로 둠
 *        b가 없음 (mv 뒤에 b를 지우거나 옮김) → 되돌릴 것 없음. 실패로 두면 되돌리기가 계속 막힌다
 *   2) 원래 b를 백업에서 살림 (b 자리가 비었을 때만)
 *   1)이 끝난 뒤 2)만 실패해도 다시 되돌리면 1)은 b가 없어서 건너뛰고 2)만 마저 함
 */
static int restore_move(const Change *c, const char *bk, int id)
{
    struct stat a, b, k;
    int have_bk = lstat(bk, &k) == 0;

    if (lstat(c->dest, &b) == 0) {
        if (lstat(c->path, &a) < 0) {
            if (errno != ENOENT || move_tree(c->dest, c->path) < 0)
                return -1;
        } else if (have_bk && !same_entry(bk, c->dest, &k, &b)) {
            if (restore_aside(c->dest, c->path, id) < 0)
                return -1;
        }
    } else if (errno != ENOENT) {
        return -1;
    }

    if (!have_bk || lstat(c->dest, &b) == 0)
        return 0;
    return errno == ENOENT ? move_tree(bk, c->dest) : -1;
}

/* 없으면 만들고, 이미 있으면 그냥 성공 */
static int mkdir_if_missing(const char *p)
{
    return (mkdir(p, 0700) == 0 || errno == EEXIST) ? 0 : -1;
}

/* ═════════════════════ 저널 ═════════════════════ */

/*
 * 저장 위치 = $SAFESH_HOME, 없으면 ~/.safesh
 *   SAFESH_HOME → 테스트가 진짜 ~/.safesh를 안 건드리게 바꿔 끼우는 용도
 */
static int base_dir(char *out, size_t cap)
{
    const char *e = getenv("SAFESH_HOME");
    const char *h = getenv("HOME");
    int n;

    if (e && *e)
        n = snprintf(out, cap, "%s", e);
    else if (h)
        n = snprintf(out, cap, "%s/.safesh", h);
    else
        return -1;
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

static int journal_path(char *out, size_t cap)
{
    char base[BIG];

    if (base_dir(base, sizeof base) < 0)
        return -1;
    return snprintf(out, cap, "%s/journal", base) >= (int)cap ? -1 : 0;
}

/*
 * 저널 끝에 한 줄 덧붙이기
 *   O_APPEND + write 한 번 → 줄이 중간에 섞이지 않음
 */
static int journal_append(const char *text)
{
    char jp[BIG];
    size_t len = strlen(text);
    int fd;

    if (journal_path(jp, sizeof jp) < 0 || (fd = open(jp, O_WRONLY | O_CREAT | O_APPEND, 0600)) < 0)
        return -1;
    ssize_t w = write(fd, text, len);
    //  O_APPEND는 "끝으로 이동한 뒤 쓰기"를 원자적으로 해줌 -> 셸 두 개가 동시에 써도 줄이 서로 섞이지 않는다 !!
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

/*
 * 저널 한 줄 → 탭 기준으로 칸 나누기. 칸 수 반환
 *   "1\tundo\tDEL..." → f[0]="1", f[1]="undo", f[2]="DEL" ...
 *   탭 자리에 '\0'을 넣어 자름 → 복사 없음
 */
static int split_tabs(char *line, char *f[], int max)
{
    int n = 0;

    line[strcspn(line, "\n")] = '\0'; // 끝의 \n을 \0으로.
    f[n++] = line;
    for (char *p = line; *p && n < max; p++) {
        if (*p == '\t') {
            *p = '\0';
            f[n++] = p + 1;
        }
    }
    return n;
}

/* 새 변경 번호 = 저널에 나온 가장 큰 번호 + 1 (저널 없으면 1) */
static int next_id(void)
{
    char jp[BIG], line[BIG], *f[8];
    int max = 0;
    FILE *fp;

    if (journal_path(jp, sizeof jp) < 0 || !(fp = fopen(jp, "r")))
        return 1;
    while (fgets(line, sizeof line, fp)) {
        if (split_tabs(line, f, 8) >= 2) {
            int id = atoi(f[0]);
            if (id > max)
                max = id;
        }
    }
    fclose(fp);
    return max + 1;
}

/*
 * 아직 안 되돌린 것 중 마지막 번호 찾기 (없으면 0)
 *   되돌리기 = 항상 맨 위부터 꺼냄 → 스택으로 충분
 *   undo 줄   → 새 번호면 push
 *   undone 줄 → 맨 위와 같으면 pop
 *   예) 1,2 기록 → 2 undone → 3 기록  ⇒ 스택 [1,3] → 다음 되돌리기는 3
 */
static int last_active_id(void)
{
    static int stack[1024];
    char jp[BIG], line[BIG], *f[8];
    int top = 0;
    FILE *fp;

    if (journal_path(jp, sizeof jp) < 0 || !(fp = fopen(jp, "r")))
        return 0;
    while (fgets(line, sizeof line, fp)) {
        if (split_tabs(line, f, 8) < 2)
            continue;
        int id = atoi(f[0]);
        if (strcmp(f[1], "undone") == 0) {
            if (top > 0 && stack[top - 1] == id)
                top--;
        } else if (strcmp(f[1], "undo") == 0 && (top == 0 || stack[top - 1] != id)) {
            if (top == 1024) { /* 꽉 참 → 가장 오래된 것 버림 */
                memmove(stack, stack + 1, sizeof stack - sizeof stack[0]);
                top--;
            }
            stack[top++] = id;
        }
    }
    fclose(fp);
    return top ? stack[top - 1] : 0;
}

/* ═════════════════════ ② 백업 (워커 스레드) ═════════════════════ */

/* 메인 ↔ 워커가 같이 보는 작업 상태. mu로 잠그고 읽고 씀 */
typedef struct {
    const UndoPlan *plan;
    char dir[BIG]; /* backup/<번호> */
    int done;      /* 끝낸 개수 → 진행률 */
    int failed;    /* 실패하면 1 */
    int err; /* 실패 원인 errno. errno는 스레드마다 따로 → 여기 담아 메인에 전달 */
    int finished; /* 워커가 다 끝나면 1 */
    pthread_mutex_t mu;
    pthread_cond_t cv;
} Job;

/*
 * 메모 한 줄 백업 → backup/<번호>/<순서>
 *   DEL  → 하드링크 (rm은 이름표만 뗌 → 내용 살아 있음)
 *   MOVE → b가 원래 있었으면 b를 하드링크 (mv가 b를 덮어써서 없앰)
 *   MOD  → 복사 (cp, >는 같은 파일 내용을 고침 → 하드링크면 백업도 같이 바뀜)
 *   NEW  → 할 거 없음 (되돌릴 때 지우기만 하면 됨)
 */
static int backup_one(const Change *c, const char *dir, int i)
{
    char bk[BIG];
    struct stat st;

    snprintf(bk, sizeof bk, "%s/%d", dir, i);
    switch (c->kind) {
    case CH_DEL:
        return save_tree(c->path, bk);
    case CH_MOVE:
        return lstat(c->dest, &st) == 0 ? save_tree(c->dest, bk) : 0;
    case CH_MOD:
        return copy_file(c->path, bk);
    default:
        return 0;
    }
}

/*
 * 워커 스레드 본체
 *   하나 끝날 때마다 done++ → signal (메인이 진행률 갱신)
 *   실패하면 바로 멈춤
 *   다 끝나면 finished = 1 → signal (메인이 대기 끝냄)
 */
static void *backup_worker(void *arg)
{
    Job *j = arg;

    for (int i = 0; i < j->plan->n; i++) { // 메모를 하나씩 가져와서 backup_one으로 처리함
        // 느린작업은 lock 밖에
        int r = backup_one(&j->plan->items[i], j->dir, i);
        //errno를 지역변수에 저장. 뒤에서 부르는 lock 등의 함수에서 errno가 바뀔수있음.
        int e = errno;

        pthread_mutex_lock(&j->mu); // lock
        j->done = i + 1;            //진행률 갱신
        if (r < 0) {                // 실패한 경우 처리
            j->failed = 1;
            j->err = e;
        }
        pthread_cond_signal(&j->cv);  //signal로 main 꺠움.
        pthread_mutex_unlock(&j->mu); // 잠금 해제
        if (r < 0)                    // 실패 시 즉시 멈춤
            break;
    }
    pthread_mutex_lock(&j->mu);
    j->finished = 1;
    pthread_cond_signal(&j->cv);
    pthread_mutex_unlock(&j->mu);
    return NULL;
}

/*
 * 순서: 폴더 준비 → 워커 시작 → 메인은 진행률 그리며 대기 → 저널 기록
 *   백업 실패 → 백업 폴더 지우고 -1 → 호출한 쪽은 명령 실행 X
 *   저널은 백업이 다 성공한 뒤에만 적음 → 반쪽짜리 기록 없음
 */
int undo_backup(const UndoPlan *plan, const char *line)
{
    char base[BIG], tmp[BIG], clean[MAX_LINE], text[BIG];
    pthread_t th;
    Job j;
    int id, show = isatty(STDERR_FILENO); /* 화면일 때만 진행률 (파일로 나갈 땐 X) */

    if (plan->n == 0)
        return 0;

    /* 폴더 준비: base → base/backup → base/backup/<번호> */
    if (base_dir(base, sizeof base) < 0 || mkdir_if_missing(base) < 0)
        return -1;
    snprintf(tmp, sizeof tmp, "%s/backup", base);
    if (mkdir_if_missing(tmp) < 0)
        return -1;
    id = next_id();

    memset(&j, 0, sizeof j);
    j.plan = plan;
    snprintf(j.dir, sizeof j.dir, "%s/backup/%d", base, id);
    rm_tree(j.dir); /* 지난번 실패로 남은 찌꺼기 제거 */
    if (mkdir(j.dir, 0700) < 0)
        return -1;

    pthread_mutex_init(&j.mu, NULL);
    pthread_cond_init(&j.cv, NULL);
    if (pthread_create(&th, NULL, backup_worker, &j) != 0) {
        rm_tree(j.dir);
        return -1;
    }

    /* 메인: 신호 올 때마다 "백업 중 3/12" 갱신. \r → 같은 줄 덮어쓰기 */
    pthread_mutex_lock(&j.mu);
    // 워커는 파일 끝날 때마다 signal보냄. 깰때마다 진행률 찍고 finished 확인 후 아직이면 다시 잠
    while (!j.finished) {
        pthread_cond_wait(&j.cv, &j.mu);
        if (show)
            // lock잡고나서 j.done같은 공유변수에 접근함
            fprintf(stderr, "\r백업 중 %d/%d", j.done, plan->n);
    }
    pthread_mutex_unlock(&j.mu);
    pthread_join(th, NULL);
    pthread_mutex_destroy(&j.mu);
    pthread_cond_destroy(&j.cv);
    if (show)
        fprintf(stderr, "\r\033[K"); /* 진행률 줄 지우기 */

    if (j.failed) {
        fprintf(stderr, "safesh: 백업 실패: %s. 명령을 실행하지 않습니다.\n", strerror(j.err));
        rm_tree(j.dir);
        return -1;
    }

    /* 명령줄 속 탭·줄바꿈 → 공백 (저널 칸 보호) */
    snprintf(clean, sizeof clean, "%s", line ? line : "");
    for (char *p = clean; *p; p++)
        if (*p == '\t' || *p == '\n')
            *p = ' ';

    /* 메모 한 줄 = 저널 한 줄
     * 형식: 번호  undo  종류  순서  시각  원래경로  목적지(없으면 -)  명령줄 */
    for (int i = 0; i < plan->n; i++) {
        const Change *c = &plan->items[i];
        snprintf(text, sizeof text, "%d\tundo\t%s\t%d\t%ld\t%s\t%s\t%s\n", id, KIND_NAME[c->kind],
                 i, (long)time(NULL), c->path, c->dest[0] ? c->dest : "-", clean);
        if (journal_append(text) < 0) {
            rm_tree(j.dir);
            return -1;
        }
    }
    return id;
}

/* ═════════════════════ ③ 되돌리기 ═════════════════════ */

/*
 * 메모 한 줄을 반대로
 *   DEL  → 백업을 원래 자리로 옮김
 *          원본이 그대로 있음 (rm -i에서 n) → 건너뜀
 *          같은 이름으로 새로 만든 파일이 있음 → 덮지 않고 원본을 옆 이름으로 살림
 *          폴더가 남아 있음 (rm -rf가 일부만 지움) → 안에서 없어진 것만 채움 (merge_tree)
 *   MOVE → b를 a로 옮김 → 백업해 둔 원래 b 살리기 (restore_move)
 *          mv가 안 일어남 → 건너뜀
 *          같은 이름 a를 새로 만듦 → 새 a는 두고, 옮겨 간 a를 옆 이름으로 살림
 *          mv 뒤에 b가 없어짐 → 원래 b만 살림
 *   MOD  → 백업 내용을 원래 파일에 복사
 *   NEW  → 그 파일 삭제 (이미 없으면 성공 취급. 경로 중간이 파일이어도 없는 것)
 *          폴더면 통째로 삭제 (격리 반영은 폴더도 새로 만든다)
 * 옮기기는 move_tree: 백업 폴더와 다른 파일시스템이면 rename 대신 복사 + 삭제
 */
static int restore_one(const Change *c, const char *dir, int i, int id)
{
    char bk[BIG];
    struct stat st;

    snprintf(bk, sizeof bk, "%s/%d", dir, i);
    switch (c->kind) {
    case CH_DEL:
        return merge_tree(bk, c->path, id);
    case CH_MOVE:
        return restore_move(c, bk, id);
    case CH_MOD:
        return copy_file(bk, c->path);
    case CH_NEW:
        if (lstat(c->path, &st) < 0)
            return (errno == ENOENT || errno == ENOTDIR) ? 0 : -1;
        return S_ISDIR(st.st_mode) ? rm_tree(c->path) : unlink(c->path);
    }
    return -1;
}

/*
 * 순서: 마지막 번호 찾기 → 그 번호 줄 모으기 → 역순으로 복구 → undone 기록 → 백업 폴더 삭제
 *   역순 이유: 실행 순서의 반대로 풀어야 앞 변경이 뒤 변경을 안 꼬음
 *   하나라도 실패 → undone 안 적음 → 원인 고치고 다시 되돌리기 가능
 */
int undo_last(void)
{
    static UndoPlan p; /* 64KB → 스택 말고 static */
    char jp[BIG], line[BIG], base[BIG], dir[BIG], text[64], *f[8];
    int id, fail = 0;
    FILE *fp;

    if ((id = last_active_id()) == 0)
        return 0;
    if (journal_path(jp, sizeof jp) < 0 || base_dir(base, sizeof base) < 0 ||
        !(fp = fopen(jp, "r")))
        return -1;

    /* 그 번호의 줄만 골라 순서(f[3]) 자리에 넣음 */
    p.n = 0;
    while (fgets(line, sizeof line, fp)) {
        if (split_tabs(line, f, 8) < 7 || atoi(f[0]) != id || strcmp(f[1], "undo") != 0)
            continue;
        int idx = atoi(f[3]);
        if (idx < 0 || idx >= UNDO_MAX_CHANGES)
            continue;
        Change *c = &p.items[idx];
        for (c->kind = 0; c->kind < 4 && strcmp(KIND_NAME[c->kind], f[2]) != 0; c->kind++)
            ; /* "DEL" → CH_DEL 처럼 이름 → 번호 */
        snprintf(c->path, sizeof c->path, "%s", f[5]);
        snprintf(c->dest, sizeof c->dest, "%s", strcmp(f[6], "-") == 0 ? "" : f[6]);
        if (idx + 1 > p.n)
            p.n = idx + 1;
    }
    fclose(fp);

    snprintf(dir, sizeof dir, "%s/backup/%d", base, id);
    for (int i = p.n - 1; i >= 0; i--) {
        if (restore_one(&p.items[i], dir, i, id) < 0) {
            fprintf(stderr, "safesh: 되돌리기 실패: %s (%s)\n", p.items[i].path, strerror(errno));
            fail = 1;
        }
    }
    if (fail)
        return -1;

    snprintf(text, sizeof text, "%d\tundone\t%ld\n", id, (long)time(NULL));
    if (journal_append(text) < 0)
        return -1;
    rm_tree(dir);
    return id;
}
