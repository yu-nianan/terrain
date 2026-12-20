# terrain 工程 -- 给有 make 的机器用的备选构建（本机没装 make，日常请用 build.ps1）
#
#   make            编译 -> build/terrain.exe
#   make run-dump   导出 PGM/PPM 到 out/
#   make run-bench  打印 512x512 全图重算耗时
#   make clean      清理 build/ 和 out/

CC      ?= gcc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra
CPPFLAGS = -Isrc -Ivendor/raylib/include
LDFLAGS  =
LIBS     = -Lvendor/raylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm

# raylib_compat.c 是链接补丁（__imp__wassert / stat64i32），缺了链接会断，见 bugs/BUGS.md 第 1 条
SRC  = src/main.c src/perlin.c src/terrain.c src/raylib_compat.c
OBJ  = $(SRC:src/%.c=build/%.o)
EXE  = build/terrain.exe

all: $(EXE)

build:
	mkdir -p build

build/%.o: src/%.c src/perlin.h src/terrain.h | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(EXE): $(OBJ)
	$(CC) $(OBJ) $(LDFLAGS) $(LIBS) -o $@

run-dump: $(EXE)
	mkdir -p out
	./$(EXE) --dump out

run-bench: $(EXE)
	./$(EXE) --bench

clean:
	rm -rf build out

.PHONY: all build run-dump run-bench clean
