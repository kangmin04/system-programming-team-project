# safesh 통합 빌드
#
#   make               셸(safesh) 빌드
#   make test          자동 테스트 전부 빌드 후 실행 (하나라도 실패하면 멈춘다)
#   make clean         빌드 결과 삭제
#   make format        코드 형식 자동 정리 (clang-format)
#   make format-check  형식 검사만 (PR CI와 같다)
#
# 각 테스트는 자기 모듈 .c 파일만 붙여서 빌드한다.
# 그래서 다른 사람 파일이 미완성이어도 자기 테스트는 돌아간다.
#
# -D_DEFAULT_SOURCE: -std=c11만 주면 lstat, mkdtemp, setenv 같은 POSIX 함수 선언이 숨겨진다.
#                    파일마다 기능 매크로를 넣는 대신 여기서 한 번에 켠다.

CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -g
CPPFLAGS += -Iinclude -D_DEFAULT_SOURCE
LDLIBS  = -pthread -lncursesw

HDRS = $(wildcard include/*.h)
SRCS = src/main.c src/builtin.c src/ui.c src/parse.c src/exec.c src/lineedit.c src/complete.c \
       src/undo.c src/errtrans.c src/tui_timeline.c src/isolate.c

TESTS = build/test_parse build/test_complete build/test_errtrans build/test_undo \
        build/test_timeline build/test_isolate

safesh: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -pthread -o $@ $(SRCS) $(LDLIBS)

build:
	mkdir -p build

build/test_parse: tests/test_parse.c src/parse.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_parse.c src/parse.c

build/test_complete: tests/test_complete.c src/complete.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_complete.c src/complete.c

build/test_errtrans: tests/test_errtrans.c src/errtrans.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_errtrans.c src/errtrans.c

build/test_undo: tests/test_undo.c src/undo.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -pthread -o $@ tests/test_undo.c src/undo.c

build/test_timeline: tests/test_timeline.c src/tui_timeline.c src/undo.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -pthread -o $@ tests/test_timeline.c src/tui_timeline.c \
		src/undo.c -lncursesw

# 진짜 ./safesh를 가짜 터미널에 띄워 치는 끝-끝 테스트라 safesh가 먼저 있어야 한다
build/test_isolate: tests/test_isolate.c | build safesh
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_isolate.c -lutil

# 줄 편집기는 손으로 쳐 봐야 하는 데모라 test에 넣지 않는다: ./build/test_lineedit
build/test_lineedit: tests/test_lineedit.c src/lineedit.c src/complete.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_lineedit.c src/lineedit.c src/complete.c

tests: $(TESTS) build/test_lineedit

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t > build/last.log 2>&1 || { cat build/last.log; echo "FAIL: $$t"; exit 1; }; tail -1 build/last.log; done
	@echo "== 전부 통과"

clean:
	rm -rf safesh build

CLANG_FORMAT ?= clang-format
FMT_FILES = $(wildcard src/*.c include/*.h tests/*.c)

format:
	$(CLANG_FORMAT) -i $(FMT_FILES)

format-check:
	$(CLANG_FORMAT) --dry-run --Werror $(FMT_FILES)

.PHONY: tests test clean format format-check
