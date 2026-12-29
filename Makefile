# LongPaopao Cursor - GNU Makefile (MinGW-w64 / MSYS2 / Clang / Linux cross-compile)
# Usage:
#   make              # Build both Desktop GUI (.exe) and CLI (.exe)
#   make desktop      # Build Desktop GUI binary only
#   make cli          # Build CLI / benchmark / preview binary only
#   make benchmark    # Build & run 100% / 150% DPI render benchmark (Windows)
#   make preview      # Build & generate 12-tile preview sheet (Windows)
#   make clean        # Remove build/ artifacts

ifeq ($(OS),Windows_NT)
  CXX ?= g++
  MKDIR_P = if not exist $(BUILD_DIR) mkdir $(BUILD_DIR)
  RM_RF   = if exist $(BUILD_DIR) rmdir /s /q $(BUILD_DIR)
else
  CXX ?= x86_64-w64-mingw32-g++
  MKDIR_P = mkdir -p $(BUILD_DIR)
  RM_RF   = rm -rf $(BUILD_DIR)
endif

BUILD_DIR   := build
SRC         := src/main.cpp
HEADERS     := $(wildcard src/*.h)
DESKTOP_EXE := $(BUILD_DIR)/ShuBeanCursorDesktop.exe
CLI_EXE     := $(BUILD_DIR)/ShuBeanCursor.exe

CXXFLAGS ?= -std=c++20 -O3 -ffast-math -mavx2 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -Isrc -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DUNICODE -D_UNICODE
ifneq ($(findstring clang,$(CXX)),)
  # Clang handles UTF-8 sources by default
else
  CXXFLAGS += -finput-charset=UTF-8 -fexec-charset=UTF-8
endif

LDFLAGS  ?= -static -static-libgcc -static-libstdc++
LDLIBS   := -luser32 -lgdi32 -lshell32 -lpsapi -lwinmm -ldwmapi

.PHONY: all desktop cli benchmark preview clean

all: $(DESKTOP_EXE) $(CLI_EXE)

desktop: $(DESKTOP_EXE)

cli: $(CLI_EXE)

$(BUILD_DIR):
	$(MKDIR_P)

$(DESKTOP_EXE): $(SRC) $(HEADERS) | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -mwindows $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

$(CLI_EXE): $(SRC) $(HEADERS) | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

benchmark: $(CLI_EXE)
	./$(CLI_EXE) --benchmark

preview: $(CLI_EXE)
	./$(CLI_EXE) --preview-sheet $(BUILD_DIR)/preview_sheet.png

clean:
	$(RM_RF)
