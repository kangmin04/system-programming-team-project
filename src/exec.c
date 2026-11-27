/* exec.c — 실행기 (F1 명령 실행) + Ctrl+C 안전 처리 (F2)
 *
 * ===========================================================================
 * F1. 파서가 만든 Pipeline을 받아서 fork / exec / pipe / dup2로 실행한다.
 *
 *   ls -l | grep c | wc -l > out.txt
 *
 *   [ls -l] --pipe0--> [grep c] --pipe1--> [wc -l] --> out.txt
 *
 *   1. 명령이 n개면 pipe는 n-1개. 명령마다 pipe -> fork 순서로 부른다.
 *   2. 자식은 앞 pipe의 읽는 쪽을 0번에, 뒤 pipe의 쓰는 쪽을 1번에 dup2로 끼우고,
 *      그다음 < > >> 파일을 open + dup2 한 뒤 execvp 한다.
 *      (파이프보다 리다이렉션을 나중에 해야 리다이렉션이 이긴다. bash와 같다)
 *   3. 부모는 다 쓴 pipe 끝을 바로 close 한다.
 *      안 닫으면 뒤 명령(wc 등)이 입력이 끝난 줄 모르고 영원히 기다린다.
 *   4. 전부 fork 한 뒤 waitpid로 기다리고, 마지막 명령의 종료 코드를 돌려준다.
 *
 * 내장 명령(cd, exit, 되돌리기)은 여기로 오기 전에 파서 쪽 run_builtin이 처리한다.
 *
 * ===========================================================================
 * F2. Ctrl+C를 누르면 실행 중인 명령만 멈추고 셸은 안 꺼지게 한다.
 *
 *   Ctrl+C가 시그널이 되는 과정 (강의자료 6장 Figure 6.6)
 *     터미널 드라이버가 VINTR 문자를 보고, ISIG가 켜져 있으면
 *     "포그라운드 프로세스 그룹"에 SIGINT를 보낸다.
 *
 *   그래서 두 겹으로 막는다.
 *   (1) 명령을 셸과 다른 프로세스 그룹에 넣고, 터미널의 포그라운드를 그 그룹으로 넘긴다.
 *       -> Ctrl+C가 명령에게만 가고 셸에는 아예 안 온다.          (setpgid, tcsetpgrp)
 *       -> 명령이 끝나면 터미널을 셸이 되찾는다.
 *   (2) 그래도 셸에 SIGINT가 오면 아무것도 안 하는 핸들러가 받는다.  (sigaction)
 *       6장 p.26 처리 방식 3번(핸들러). 셸은 죽지 않는다.
 *
 *   자식은 exec 전에 시그널을 SIG_DFL(기본 동작)로 되돌린다. (6장 p.26 처리 방식 1번)
 *     SIG_IGN(무시)은 fork와 exec를 지나도 그대로 물려가기 때문이다.
 *     안 되돌리면 sleep 100도 Ctrl+Z, Ctrl+\ 를 무시하게 된다.
 *
 *   명령이 시그널로 죽었으면 터미널 설정을 원래대로 돌려놓는다.
 *     6장 Figure 6.5 "Ctrl-C kills a program. It leaves terminal unrestored."
 *     play_again4.c의 tty_mode(0) / tty_mode(1)과 같은 방법이다.
 * ===========================================================================
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "shell.h"

/* shell_init_signals()를 불렀는지. 부른 셸만 프로세스 그룹과 터미널을 다룬다.
 * (bash도 대화형일 때만 이렇게 한다. 테스트 프로그램처럼 안 부른 경우는 건드리지 않는다) */
static int signals_ready = 0;

/* ---------------------------------------------------------------------------
 * F2: 셸 쪽 시그널 설정
 * ------------------------------------------------------------------------- */

/* 아무것도 안 하는 SIGINT 핸들러. 셸이 죽지 않게만 한다. (6장 sigdemo1.c의 f()와 같은 자리) */
static void on_sigint(int sig)
{
    (void)sig;
}

/* main()이 시작할 때 한 번 부른다.
 *   SIGINT  (Ctrl+C) : 빈 핸들러로 받는다.
 *                      SA_RESTART를 줘서, 핸들러 때문에 끊긴 read/write/waitpid는
 *                      커널이 자동으로 다시 시작한다.
 *                      그래도 EINTR 검사는 남겨 둔다. SA_RESTART는 이 SIGINT 핸들러에만 걸리고,
 *                      나중에 다른 핸들러가 생기거나 재시작되지 않는 시스템 콜을 쓰면 다시 EINTR이 온다.
 *                      (프롬프트에서는 입력기가 raw 모드에서 ISIG를 꺼서 Ctrl+C가 0x03 바이트로 온다)
 *   SIGQUIT (Ctrl+\) : 무시. sigdemo2.c처럼 셸이 "Quit (core dumped)"로 죽는 걸 막는다
 *   SIGTSTP (Ctrl+Z) : 무시. 우리 셸은 fg/bg가 없어서 셸이 멈추면 되살릴 방법이 없다
 *   SIGTTOU          : 무시. 명령이 끝나고 tcsetpgrp로 터미널을 되찾을 때
 *                      셸은 잠깐 백그라운드라서, 무시하지 않으면 커널이 셸을 멈춰 버린다
 *
 * sigaction은 signal()의 발전판이다. 같은 일을 하면서 SA_RESTART 같은 옵션을 고를 수 있다. */
void shell_init_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa); // sigaction 구조체 전체를 0으로 (쓰레기 값 방지)
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask); // 핸들러 실행 중 추가로 막을 시그널 없음
    sa.sa_flags = SA_RESTART; /* 핸들러 때문에 끊긴 시스템 콜을 자동으로 다시 시작 */
    // SIG_DFL, SIG_IGN은 exec 후에도 설정 그대론데, 핸들러 방식만 exec 후에 SIG_DFL로 바뀐다.
    // (자식이 Ctrl+C 받은 건 무시되면 안 되기에)
    sigaction(SIGINT, &sa, NULL);

    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);

    signals_ready = 1;
}

/* ---------------------------------------------------------------------------
 * 자식 쪽 준비
 * ------------------------------------------------------------------------- */

/* F2: 셸이 바꿔 둔 시그널 설정을 자식에서 기본 동작(SIG_DFL)으로 되돌린다.
 * SIG_IGN은 exec 뒤에도 남는다. SIGPIPE도 되돌린다(yes | head 에서 yes가 끝나야 하므로). */
static void child_reset_signals(void)
{
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
}

/* 격리 훅 (2차 확장). fork 뒤 exec 전에 불린다. 지금은 아무것도 안 한다. */
static int isolate_prepare(const Cmd *c)
{
    (void)c;
    return 0;
}

/* from을 to 번호로 옮기고 원래 fd는 닫는다. */
/*
          0        1          2        3
open 후   [터미널] [터미널]   [파이프]  [a.txt]
dup2(3,1)[터미널] [a.txt]   [파이프]  [a.txt]   1번이 가리키던 터미널을 끊고 3번과 같은 곳을 가리킴
close(3) [터미널] [a.txt]   [파이프]  [ 빈칸 ]   이제 a.txt는 1번으로만 열려 있음
*/
static void move_fd(int from, int to)
{
    // open이 이미 원하는 번호(to)를 줬으면 옮길 필요 없음. 여기서 close하면 방금 연 파일이 닫혀 버림
    if (from < 0 || from == to)
        return;
    if (dup2(from, to) < 0) {
        perror("safesh: dup2");
        _exit(1);
    }
    close(from);
}

/* path를 열어서 target(0 또는 1)에 붙인다. 실패하면 -1. */
static int redirect_fd(const char *path, int flags, int target)
{
    int fd = open(path, flags, 0644); // 가장 낮은 fd를 받음
    if (fd < 0) {
        fprintf(stderr, "safesh: %s: %s\n", path, strerror(errno));
        return -1;
    }
    move_fd(fd, target);
    return 0;
}

/* 자식 프로세스에서 실행. 절대 리턴하지 않는다.
 *   in_fd     : stdin으로 쓸 fd (없으면 -1)
 *   out_fd    : stdout으로 쓸 fd (없으면 -1)
 *   unused_fd : 이번 파이프의 읽는 쪽. 자식은 안 쓰니까 닫는다 (없으면 -1)
 *   errpipe   : stderr 가로채기용 파이프 (안 쓰면 {-1, -1})
 *   jc        : 1이면 프로세스 그룹과 터미널을 다룬다 (F2)
 *   pgid      : 들어갈 그룹 번호. 0이면 내가 그룹장 (첫 명령) */
static void run_child(const Cmd *c, int in_fd, int out_fd, int unused_fd, const int errpipe[2],
                      const struct launch_opts *o, int jc, pid_t pgid)
{
    /* F2: 새 그룹에 들어가고, 첫 명령이면 터미널을 우리 그룹으로 가져온다.
     * 부모도 같은 일을 한다. fork 뒤 누가 먼저 돌지 몰라서 양쪽에서 부른다.
     * 시그널을 되돌리기 "전에" 해야 한다. 아직 SIGTTOU를 무시하는 상태라
     * 백그라운드에서 tcsetpgrp를 불러도 멈추지 않는다. */
    if (jc) {
        setpgid(0, pgid);
        if (pgid == 0)
            tcsetpgrp(STDIN_FILENO, getpgrp());
    }
    child_reset_signals();

    if (unused_fd >= 0)
        close(unused_fd);

    move_fd(in_fd, STDIN_FILENO);   /* 앞 명령의 출력 -> 내 입력 */
    move_fd(out_fd, STDOUT_FILENO); /* 내 출력 -> 뒤 명령의 입력 */

    if (errpipe[1] >= 0) {
        close(errpipe[0]);
        move_fd(errpipe[1], STDERR_FILENO);
    }

    /* 리다이렉션은 파이프 연결 뒤에 해야 파이프를 덮어쓴다 */
    if (c->in && redirect_fd(c->in, O_RDONLY, STDIN_FILENO) < 0)
        _exit(1);

    if (c->out) { // > 인 경우다. out의 파일에 출력을 적어야하니 파일을 열거나 만들어야함. (>면 O_TRUNC, >>면 O_APPEND)
        int flags = O_WRONLY | O_CREAT | (c->append ? O_APPEND : O_TRUNC);
        if (redirect_fd(c->out, flags, STDOUT_FILENO) < 0)
            _exit(1);
    }

    if (o && o->isolate && isolate_prepare(c) < 0)
        _exit(1);

    /* "> 파일"처럼 명령 없이 리다이렉션만 있으면 파일만 만들고 끝 (bash와 같음) */
    if (c->argv[0] == NULL)
        _exit(0);

    execvp(c->argv[0], c->argv);

    /* 여기까지 왔으면 exec 실패. exit가 아니라 _exit: 부모한테서 복사된 stdio 버퍼를 또 내보내지 않게 */
    if (errno == ENOENT) {
        fprintf(stderr, "safesh: %s: 명령을 찾을 수 없어요\n", c->argv[0]);
        _exit(127);
    }
    fprintf(stderr, "safesh: %s: %s\n", c->argv[0], strerror(errno));
    _exit(126);
}

/* ---------------------------------------------------------------------------
 * 부모 쪽: stderr 가로채기 (F6에서 씀)
 * ------------------------------------------------------------------------- */

static void write_all(int fd, const char *buf, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, buf, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return;
        }
        buf += w;
        n -= (size_t)w;
    }
}

/* buf에 chunk를 덧붙이되, 넘치면 앞부분을 버려서 마지막 (cap-1)바이트만 남긴다. */
static void keep_tail(char *buf, size_t cap, size_t *len, const char *chunk, size_t n)
{
    size_t room = cap - 1;

    if (n >= room) {
        memcpy(buf, chunk + (n - room), room);
        *len = room;
    } else {
        if (*len + n > room) {
            size_t drop = *len + n - room;
            memmove(buf, buf + drop, *len - drop);
            *len -= drop;
        }
        memcpy(buf + *len, chunk, n);
        *len += n;
    }
    buf[*len] = '\0';
}

/* 자식들의 stderr가 들어오는 파이프를 한 번 읽는다.
 * 읽은 내용은 화면에 그대로 내보내고, 끝부분은 errbuf에 보관한다(len은 지금까지 보관한 길이).
 * 돌려주는 값: 1 = 읽었음, 0 = EOF(쓰는 쪽이 다 닫힘)나 오류라서 이제 그만 읽음 */
static int pump_once(int fd, char *errbuf, size_t errcap, size_t *len)
{
    char chunk[1024];
    ssize_t n;

    do {
        n = read(fd, chunk, sizeof chunk);
    } while (n < 0 && errno == EINTR);
    if (n <= 0)
        return 0;
    write_all(STDERR_FILENO, chunk, (size_t)n);
    keep_tail(errbuf, errcap, len, chunk, (size_t)n);
    return 1;
}

/* ---------------------------------------------------------------------------
 * 부모 쪽: 기다리기
 * ------------------------------------------------------------------------- */

/* waitpid가 준 상태를 bash식 종료 코드로 바꾼다 */
static int status_to_code(int st)
{
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) // 시그널을 받고 죽은 경우
        return 128 + WTERMSIG(st);
    return 1;
}

/* F2 Ctrl+Z: 셸은 SIGTSTP를 무시하지만 자식은 기본 동작이라 Ctrl+Z에 멈춘다.
 * 우리 셸은 fg/bg가 없으니 SIGCONT를 보내 계속 실행시킨다.
 * 파이프라인 전체를 깨워야 한다. 하나만 깨우면 파이프 건너편이 멈춰 있어서 안 끝날 수 있다. */
static void continue_all(const pid_t *pids, const int *done, int n, pid_t pgid)
{
    if (pgid > 0) {
        kill(-pgid, SIGCONT); /* 그룹 전체에 (pid 앞의 - 는 "그룹") */
        return;
    }
    for (int j = 0; j < n; j++)
        if (!done[j])
            kill(pids[j], SIGCONT);
}

/* 자식 n개를 모두 기다리고 마지막 명령의 종료 코드를 돌려준다.
 * errfd가 0 이상이면 그 파이프(자식들의 stderr)도 함께 읽어서 errbuf에 보관한다.
 *
 * read()로 EOF가 올 때까지 기다린 뒤에 waitpid하면 안 된다 (#14).
 * EOF는 쓰는 쪽을 가진 프로세스가 "모두" 닫아야 오는데,
 *   - Ctrl+Z로 멈춘 자식은 쓰는 쪽을 쥔 채 멈춰 있다
 *     -> EOF가 안 와서 SIGCONT를 보내는 코드까지 못 가고 셸이 멈춘다.
 *   - 백그라운드 손자(xdg-open 등)가 stderr를 물려받으면 손자가 끝날 때까지 안 온다.
 * 그래서 poll로 파이프를 짧게(50ms) 기다리고, 그 사이사이 waitpid(WNOHANG)로
 * 자식의 멈춤·종료를 확인한다. 파이프를 계속 비우니 "파이프가 꽉 차서 자식이
 * write에서 멈추는" 일도 없다.
 *
 *   WNOHANG   : 자식이 아직 실행 중이면 기다리지 말고 바로 0을 돌려준다
 *   WUNTRACED : 자식이 멈춰도(Ctrl+Z) 알려 준다 (WIFSTOPPED) */
static int wait_all(const pid_t *pids, int n, pid_t pgid, int errfd, char *errbuf, size_t errcap,
                    int *stopped)
{
    int done[MAX_CMDS] = {0};
    int codes[MAX_CMDS];
    int left = n;
    size_t len = 0;

    while (left > 0) {
        /* 볼 파이프가 없으면(가로채기 안 함, 또는 이미 EOF) waitpid에서 그냥 기다려도 된다 */
        int flags = (errfd < 0) ? WUNTRACED : (WNOHANG | WUNTRACED);

        if (errfd >= 0) {
            struct pollfd p = {.fd = errfd, .events = POLLIN};

            /* 0 = 시간 초과, -1 = 시그널로 끊김(EINTR). 둘 다 아래에서 자식 상태만 확인한다.
             * 쓰는 쪽이 다 닫히면 POLLHUP으로 깨어나고 read가 0(EOF)을 돌려준다. */
            if (poll(&p, 1, 50) > 0 && !pump_once(errfd, errbuf, errcap, &len))
                errfd = -1;
        }

        for (int i = 0; i < n; i++) {
            int st;
            pid_t r;

            if (done[i])
                continue;
            r = waitpid(pids[i], &st, flags);
            if (r == 0) /* WNOHANG: 아직 실행 중 */
                continue;
            if (r < 0) {
                // 기다리는 도중에 셸에 시그널이 오면 waitpid가 -1 리턴하고 errno = EINTR이 됨
                if (errno == EINTR)
                    break; /* 바깥 루프에서 다시 */
                perror("safesh: waitpid");
                codes[i] = 1;
            } else if (WIFSTOPPED(st)) { // 자식이 Ctrl + Z로 멈춤 상태가 된 경우
                continue_all(pids, done, n, pgid);
                *stopped = 1;
                continue;
            } else {
                codes[i] = status_to_code(st);
            }
            done[i] = 1;
            left--;
        }
    }

    /* 자식은 다 끝났다. 파이프에 이미 쌓인 내용만 마저 읽는다.
     * 손자가 쓰는 쪽을 아직 쥐고 있을 수 있으니 EOF는 기다리지 않는다(poll 시간 0).
     * 파이프 버퍼(리눅스 기본 64KB)만큼만 읽어서, 손자가 계속 써도 여기서 안 갇히게 한다. */
    for (int k = 0; errfd >= 0 && k < 64; k++) {
        struct pollfd p = {.fd = errfd, .events = POLLIN};

        if (poll(&p, 1, 0) <= 0 || !pump_once(errfd, errbuf, errcap, &len))
            break;
    }
    return codes[n - 1];
}

/* 명령이 시그널로 죽었을 때 bash처럼 한 줄 알려 준다.
 *   Ctrl+C(SIGINT) : 화면에 ^C만 찍혀 있으니 줄만 바꿔서 프롬프트가 새 줄에 뜨게 한다
 *   SIGPIPE        : yes | head 처럼 정상적인 경우가 많아서 조용히 넘어간다
 *   나머지         : "Quit", "Killed", "Segmentation fault" 같은 이름을 보여 준다 */
static void report_signal_death(int code)
{
    int sig;

    if (code <= 128)
        return;
    sig = code - 128;
    if (sig == SIGINT)
        write_all(STDERR_FILENO, "\n", 1);
    else if (sig != SIGPIPE)
        fprintf(stderr, "%s\n", strsignal(sig));
}

/* ---------------------------------------------------------------------------
 * 공개 함수
 * ------------------------------------------------------------------------- */

int exec_pipeline(const Pipeline *pl, const struct launch_opts *o, char *errbuf, size_t errcap)
{
    pid_t pids[MAX_CMDS]; /* 규칙 1: malloc 없이 고정 배열 */
    pid_t pgid = 0;       /* 명령들이 들어갈 프로세스 그룹. 첫 자식의 pid */
    int errpipe[2] = {-1, -1};
    int capture, jc, have_tty;
    int prev_read = -1, spawned = 0, failed = 0, code = 0, stopped = 0;
    struct termios saved_tty;

    if (errbuf && errcap > 0)
        errbuf[0] = '\0';
    if (!pl || pl->n <= 0)
        return 0;
    if (pl->n > MAX_CMDS) {
        fprintf(stderr, "safesh: 파이프로는 명령 %d개까지만 이을 수 있어요\n", MAX_CMDS);
        return 1;
    }

    capture = o && o->capture_stderr && errbuf && errcap > 1;
    if (capture && pipe(errpipe) < 0) {
        perror("safesh: pipe");
        capture = 0;
        errpipe[0] = errpipe[1] = -1;
    }

    /* 버퍼에 남은 출력이 fork로 복사돼서 두 번 찍히는 걸 막는다 */
    fflush(stdout);
    fflush(stderr);

    /* F2: 내가 지금 터미널의 주인(포그라운드)인지.
     * 주인일 때만 터미널 설정을 저장하고(play_again4의 tty_mode(0)),
     * shell_init_signals까지 불렀으면 프로세스 그룹과 터미널을 다룬다(jc). */
    have_tty = isatty(STDIN_FILENO) && tcgetpgrp(STDIN_FILENO) == getpgrp() &&
               tcgetattr(STDIN_FILENO, &saved_tty) == 0;
    jc = have_tty && signals_ready;

    for (int i = 0; i < pl->n; i++) {
        int last = (i == pl->n - 1);
        int fd[2] = {-1, -1};
        pid_t pid;

        /*
            - 마지막 명령 뒤에는 pipe가 없다 (last가 1)
            - pipe 명령이면 fd[0] = 3, fd[1] = 4 할당됨
        */
        if (!last && pipe(fd) < 0) {
            perror("safesh: pipe");
            failed = 1;
            break;
        }

        pid = fork();
        if (pid < 0) {
            perror("safesh: fork");
            if (!last) {
                close(fd[0]);
                close(fd[1]);
            }
            failed = 1;
            break;
        }

        // 만약 pipe로 명령 2번째라면, 부모쪽에서 읽는 쪽을 다음에 넘기고자 prev_read에 저장해뒀음. 이걸 넘기는 것
        if (pid == 0) /* 자식: 돌아오지 않는다 */
            run_child(&pl->cmds[i], prev_read, fd[1], fd[0], errpipe, o, jc, pgid);

        /* 부모 */
        pids[spawned++] = pid; // waitpid로 자식 끝날때까지 기다리기위해 pid 저장함

        /* F2: 자식을 그룹에 넣고, 첫 명령이면 터미널을 그 그룹에 넘긴다.
         * 반드시 setpgid 뒤에 tcsetpgrp. 순서가 반대면 그룹이 아직 없어서 실패한다. */
        if (jc) {
            if (pgid == 0)
                pgid = pid; /* 첫 자식이 그룹장 */
            setpgid(pid, pgid);
            if (i == 0)
                tcsetpgrp(STDIN_FILENO, pgid);
        }

        /* 다 쓴 pipe 끝을 바로 닫는다. 안 닫으면 다음 명령이 EOF를 못 받는다. */
        if (prev_read >= 0)
            close(prev_read);
        if (!last) {
            close(fd[1]);      // 부모는 쓰는 pipe를 닫음
            prev_read = fd[0]; /* 다음 명령이 읽을 쪽 (다음 명령에 넘기려고 보관)*/
        } else {
            prev_read = -1;
        }
    }

    if (prev_read >= 0)
        close(prev_read);

    /* 부모가 쓰는 쪽을 닫아야 자식들이 끝났을 때 EOF가 온다 */
    if (errpipe[1] >= 0)
        close(errpipe[1]);

    /* 전부 기다려서 좀비를 남기지 않는다. 종료 코드는 마지막 명령 기준 (bash와 같음)
     * 가로채기 중이면 stderr 파이프 읽기도 wait_all 안에서 같이 한다. */
    if (spawned > 0)
        code = wait_all(pids, spawned, jc ? pgid : 0, capture ? errpipe[0] : -1, errbuf, errcap,
                        &stopped);
    if (errpipe[0] >= 0)
        close(errpipe[0]);

    /* F2: 터미널을 셸이 되찾는다 */
    if (jc && spawned > 0)
        tcsetpgrp(STDIN_FILENO, getpgrp());

    if (stopped)
        fprintf(stderr, "safesh: Ctrl+Z(일시정지)는 지원하지 않아서 계속 실행했어요\n");

    /* F2: 시그널로 죽은 명령은 터미널 설정을 망가뜨린 채 끝났을 수 있다 (Figure 6.5).
     * play_again4.c의 ctrlc_handler가 tty_mode(1)을 부르는 것처럼 원래 설정으로 되돌린다. */
    if (!failed && code > 128) {
        if (have_tty)
            tcsetattr(STDIN_FILENO, TCSANOW, &saved_tty);
        report_signal_death(code);
    }

    return failed ? 1 : code; /* 규칙 3: 셸 내부 실패는 1 */
}

/*
ls | wc -l :
            0      1      2      3       4
부모(셸)   [터미널][터미널][터미널][ 빈칸 ][ 빈칸 ]   ← 파이프와 완전히 끊김
자식0(ls)  [터미널][파이프W][터미널][ 빈칸 ][ 빈칸 ]
자식1(wc)  [파이프R][터미널][터미널][ 빈칸 ][ 빈칸 ]

        ls ──1번──▶ [ 커널 파이프 ] ──0번──▶ wc
*/
