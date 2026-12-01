# safesh (안전한 쉘)

실수로 지우거나 덮어쓴 파일을 되돌릴 수 있는 초보자용 리눅스 셸입니다.
2026-2학기 시스템 프로그래밍 팀 프로젝트로, C로 작성했습니다.

## 무엇을 하나요
- **되돌리기**: `rm`, `mv`, `cp`, `>`, `>>`처럼 파일을 바꾸는 명령은 실행 전에 백업하고 저널에 기록합니다. `되돌리기`(또는 `undo`)를 입력하면 마지막 변경이 원래대로 돌아옵니다. 해석할 수 없는 명령은 "되돌릴 수 없어요"라고 알리고 Enter를 받은 뒤에 실행합니다.
- **변경 타임라인**: F2(또는 F7, `타임라인`)를 누르면 전체 화면 TUI로 변경 내역과 영향받은 파일을 보여 줍니다. 원하는 시점을 고르고 Enter를 누르면 그 시점까지 차례로 되돌립니다.
- **에러 번역**: 명령이 실패하면 원래 에러 아래에 쉬운 설명과 해결 방법을 한 줄로 붙입니다. 없는 명령을 치면 철자가 비슷한 명령을 제안합니다. `vim`, `less`처럼 화면을 직접 그리는 프로그램은 건드리지 않습니다.
- **힌트와 자동완성**: 입력하는 동안 명령어 설명이 뜨고, Tab으로 명령어와 파일 이름을 채웁니다. 한글도 한 글자 단위로 편집됩니다.
- **안전한 Ctrl+C**: 실행 중인 명령만 멈추고 셸은 살아 있습니다. Ctrl+Z, Ctrl+\로도 셸이 멈추거나 죽지 않습니다.

```
 ~/project | 되돌리기 3개 | F2 타임라인
safesh> cat secret.txt
cat: secret.txt: Permission denied
💡 쉽게 말하면: 권한이 없어요. ls -l로 권한을 확인하고, 필요하면 chmod를 쓰세요
```

지원 문법은 파이프 `|`, 리다이렉션 `<` `>` `>>`, 따옴표, `*` 글롭, `~`입니다. 백그라운드 실행(`&`), `if`/`for`, `$변수`, `&&`와 `;`은 지원하지 않습니다.

## 구조

```
src/      셸 소스 (모듈별 파일)
include/  모듈 사이 공용 헤더
data/     명령어 사전(commands.tsv), 에러 사전(errors.tsv)
tests/    모듈별 단독 테스트
docs/     명세서, 개발 기초 문서
```

명령 한 줄은 아래 순서로 지나갑니다.

```
입력기 ─► 파서 ─► 내장 명령 ─► 영향 분석 ─► 백업 + 저널 ─► 실행기 ─► (실패 시) 에러 번역
lineedit  parse    builtin       undo_plan     undo_backup    exec       errtrans
```

| 파일 | 내용 | 기능 |
|---|---|---|
| `main.c`, `builtin.c`, `ui.c` | 메인 루프, 상태 줄, 내장 명령(`cd`, `exit`, `되돌리기`, `타임라인`), 안내 문구 | 통합 |
| `parse.c` | 파이프 · 리다이렉션 · 따옴표 · 글롭 해석 | F1 |
| `exec.c` | fork/exec, 파이프 연결, 시그널 처리, stderr 가로채기 | F1, F2 |
| `lineedit.c`, `complete.c` | 줄 편집(termios, ANSI), 힌트와 자동완성 | F3, F4 |
| `undo.c` | 영향 분석, 백업 워커 스레드, 저널, 복구 | F5 |
| `errtrans.c` | 에러 사전 대조, 철자 제안 | F6 |
| `tui_timeline.c` | 변경 타임라인 화면 (ncursesw) | F7 |

| 구분 | 기술 |
|---|---|
| 언어 | C11 |
| 환경 | Ubuntu 24.04 (aarch64, 팀 공통 VMware VM) |
| 라이브러리 | pthread, ncursesw |
| 주요 시스템 콜 | fork, execvp, waitpid, pipe, dup2, sigaction, termios, link, rename |

## 시작하기

### 1. 준비

Linux에서만 빌드됩니다 (`/proc`, ncursesw 사용).

```bash
sudo apt install build-essential libncurses-dev
```

### 2. 빌드와 실행

```bash
make          # ./safesh 생성
./safesh      # 빈 줄에서 Ctrl+D 또는 exit로 종료
```

- 사전 파일은 `$SAFESH_DATA` → 실행 파일 옆 `data/` → 현재 폴더 `data/` 순서로 찾습니다. 못 찾아도 셸은 뜨고, 에러 설명과 철자 제안만 빠집니다.
- 백업과 저널은 `~/.safesh/`에 쌓입니다 (`backup/<번호>/`, `journal`). `SAFESH_HOME`을 지정하면 그 폴더를 씁니다. 처음부터 다시 하려면 이 폴더를 지웁니다.

### 3. 키

| 키 | 동작 |
|---|---|
| Tab | 자동완성 |
| 위, 아래 | 이전 명령 불러오기 |
| 왼쪽, 오른쪽, 백스페이스 | 커서 이동과 삭제 (한글 한 글자 단위) |
| F2 / F7 | 변경 타임라인 열기 |
| Ctrl+C | 실행 중이면 그 명령만 중단, 프롬프트에서는 입력 줄 비우기 |
| Ctrl+D | 빈 줄에서 셸 종료 |

## 개발

| 할 일 | 명령 |
|---|---|
| 빌드 | `make` |
| 테스트 | `make test` |
| 줄 편집기 데모 | `make build/test_lineedit && ./build/test_lineedit` |
| 포맷 | `make format` |
| 포맷 검사 | `make format-check` |
| 정리 | `make clean` |

- 테스트는 모듈마다 자기 `.c` 파일만 붙여서 빌드하므로, 다른 모듈이 미완성이어도 돌아갑니다. `make test`는 하나라도 실패하면 멈춥니다.
- 줄 편집기는 손으로 쳐 봐야 하는 데모라 `make test`에 들어 있지 않습니다.
- PR마다 GitHub Actions가 clang-format 18로 형식을 검사합니다. 로컬 clang-format 버전이 다르면 결과가 다를 수 있습니다.
- 브랜치, 커밋, PR 규칙은 [CONTRIBUTING.md](CONTRIBUTING.md)를 따릅니다.
- 기능 명세와 완료 기준은 [docs/safesh-spec.md](docs/safesh-spec.md), 코드를 이해하는 데 필요한 배경 지식은 [docs/safesh-basics.md](docs/safesh-basics.md)에 있습니다.

## 팀원

| 이름 | 담당 | GitHub |
|---|---|---|
| 김강민 | 되돌리기(F5), 에러 번역(F6), 메인 루프 통합 | [@kangmin04](https://github.com/kangmin04) |
| 정한희 | 실행기(F1), Ctrl+C 안전 처리(F2) | [@hanhee3997](https://github.com/hanhee3997) |
| 박현준 | 입력기(F3), 힌트와 자동완성(F4) | [@hyunjunpark0609-arch](https://github.com/hyunjunpark0609-arch) |
| 유다경 | 파서, 변경 타임라인(F7) | [@ddkkdkdk](https://github.com/ddkkdkdk) |
