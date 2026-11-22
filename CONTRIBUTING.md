# 팀 작업 규칙

## 브랜치

- `main`은 항상 빌드되고 실행되는 코드만 둡니다. 직접 푸시하지 않습니다.
- 작업은 `main`에서 새 브랜치를 만들어 진행하고, Pull Request(PR)로 합칩니다.
- 브랜치 이름: `feature/기능이름`, `fix/버그이름`, `docs/문서이름`
- 합친 브랜치는 삭제합니다. 사람별 장기 브랜치는 만들지 않습니다.

## 작업 순서

```
git switch main && git pull          # 최신 main 받기
git switch -c feature/기능이름        # 브랜치 만들기
# 코드 작성
git add <파일>
git commit -m "feat: 설명"
git push -u origin feature/기능이름
# GitHub에서 PR 생성 -> 팀원 1명 확인 -> Merge
```

## 커밋 메시지

`종류: 설명` 형식으로 씁니다.

| 종류 | 용도 |
|---|---|
| `feat` | 새 기능 |
| `fix` | 버그 수정 |
| `docs` | 문서 수정 |
| `refactor` | 동작 변경 없는 코드 정리 |
| `test` | 테스트 추가·수정 |
| `style` | 형식만 정리 (동작 변경 없음) |

커밋은 작게, 자주 합니다. 누가 무엇을 했는지가 기록으로 남아 팀 상호 평가의 근거가 됩니다.

## Pull Request

- PR 양식(`.github/pull_request_template.md`)을 채웁니다.
- 다른 팀원 1명이 코드를 읽고 승인한 뒤에 합칩니다. 본인이 올린 PR은 본인이 승인하지 않습니다.
- 합치기 전에 `main`의 최신 내용을 받아서 빌드가 되는지 확인합니다.

## 코드 형식

- 형식 규칙은 레포 루트의 `.clang-format`에 있습니다. 들여쓰기 4칸, 한 줄에 문장 하나, 함수 중괄호는 다음 줄입니다.
- 커밋 전에 한 번 자동 정리합니다. (처음 한 번 `sudo apt install clang-format`)

```
clang-format -i src/*.c include/*.h tests/*.c
```

- PR을 올리면 GitHub Actions(`format-check`)가 형식을 검사합니다. ❌가 뜨면 위 명령을 돌리고 `style: clang-format 적용` 커밋을 하나 더 올리면 됩니다. 기존 커밋을 다시 만들 필요는 없습니다.
- 주석은 건드리지 않습니다(`ReflowComments: false`). 설명용 주석, ASCII 그림을 마음껏 길게 써도 됩니다.
- 손으로 줄을 맞춘 표처럼 정리하면 안 되는 부분은 `// clang-format off` / `// clang-format on`으로 감쌉니다.

## 충돌을 줄이는 방법

- 파일 단위로 담당을 나눕니다. 같은 파일을 여러 명이 동시에 고치지 않습니다.
- 공통 파일(헤더, Makefile 등)을 고칠 때는 카톡이나 Notion에 먼저 알립니다.

## AI 도구 사용

- AI가 만든 코드는 직접 읽고 실행해 본 뒤에 커밋합니다. 이해하지 못한 코드는 올리지 않습니다.
- AI를 사용한 내용은 Notion의 `AI 사용 기록 · 프롬프트 로그`에 남깁니다. 발표 자료에 쓰입니다.
- AI가 틀린 답을 준 사례도 기록합니다.

## 올리지 않는 것

- 컴파일 결과물(`*.o`, 실행 파일)
- 개인 에디터 설정, 로그 파일
- 비밀번호, 토큰 등 개인 정보
