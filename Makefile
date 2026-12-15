# OpenDM Makefile (supports ARCH=x64 or ARCH=x86)
ARCH ?= x64

ifeq ($(ARCH),x86)
  TOOLCHAIN := tools/x86/w64devkit/bin
  ARCH_FLAGS := -m32 -march=pentium4 -msse2 -mno-sse3 -mfpmath=sse
  WINDRES_FMT := -F pe-i386
  OUT_DIR := build/x86
else
  TOOLCHAIN := tools/x64/w64devkit/bin
  ARCH_FLAGS := -m64 -march=x86-64
  WINDRES_FMT := -F pe-x86-64
  OUT_DIR := build/x64
endif

CXX := $(TOOLCHAIN)/g++.exe
WINDRES := $(TOOLCHAIN)/windres.exe

DEFS := -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8 -fexec-charset=UTF-8 $(ARCH_FLAGS) $(DEFS)
LDFLAGS_BASE := $(ARCH_FLAGS) -s -static -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
LIBS_GUI := -lwinhttp -lbcrypt -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -ladvapi32 -lpowrprof -lgdi32 -luser32 -lpsapi -lshlwapi -luxtheme
LIBS_CLI := -lwinhttp -lbcrypt -lshell32 -lole32 -luuid -ladvapi32 -luser32

COMMON_SRCS := src/common/utf8.cpp src/common/json.cpp src/common/hash.cpp src/common/format.cpp src/common/i18n.cpp src/common/storage.cpp src/common/browser_integration.cpp
ENGINE_SRCS := src/engine/rate_limiter.cpp src/engine/http_client.cpp src/engine/download_task.cpp src/engine/hls_downloader.cpp src/engine/media_downloader.cpp src/engine/site_grabber.cpp src/engine/download_manager.cpp
IPC_SRCS := src/ipc/pipe_server.cpp
UI_SRCS := src/ui/ui_helpers.cpp src/ui/theme.cpp src/ui/icons.cpp src/ui/add_dialog.cpp src/ui/progress_dialog.cpp src/ui/options_dialog.cpp src/ui/scheduler_dialog.cpp src/ui/grabber_dialog.cpp src/ui/properties_dialog.cpp src/ui/drop_target.cpp src/ui/main_window.cpp

all: $(OUT_DIR)/OpenDM.exe $(OUT_DIR)/OpenDMHost.exe $(OUT_DIR)/OpenDMTests.exe

$(OUT_DIR)/app_res.o: src/ui/app.rc src/ui/app.manifest src/ui/app.ico src/ui/resource.h
	@mkdir -p $(OUT_DIR)
	$(WINDRES) $(WINDRES_FMT) -i src/ui/app.rc -o $@

$(OUT_DIR)/OpenDM.exe: src/main.cpp $(COMMON_SRCS) $(ENGINE_SRCS) $(IPC_SRCS) $(UI_SRCS) $(OUT_DIR)/app_res.o
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) -municode -mwindows $^ -o $@ $(LDFLAGS_BASE) $(LIBS_GUI)

$(OUT_DIR)/OpenDMHost.exe: src/native_host/native_host.cpp $(IPC_SRCS)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) -mconsole $^ -o $@ $(LDFLAGS_BASE) -luser32

$(OUT_DIR)/OpenDMTests.exe: tests/test_engine.cpp $(COMMON_SRCS) $(ENGINE_SRCS) $(IPC_SRCS)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) -mconsole $^ -o $@ $(LDFLAGS_BASE) $(LIBS_CLI)

clean:
	rm -rf build/x64/* build/x86/*
