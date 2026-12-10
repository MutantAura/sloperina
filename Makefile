# sloperinaGZ (C++23 freestanding native build): see docs/ARCHITECTURE.md.
#
#   make            build bin/subsdk9 and one bin/<build id>.ips per supported game
#   make patches    build only the IPS patches (host mkips)
#   make test       syntax-check Switch-only units on host, then compile and run host unit tests
#   make dist       stage install trees in dist/ (atmosphere/, lichii/, exefs/, console/)
#   make clean
#
# Needs devkitA64 (DEVKITPRO set) and a host C++23 compiler, or ./docker-make.

PACKAGE_VERSION      ?= $(shell cat VERSION 2>/dev/null || echo 0) ($(shell git describe --tags --always --dirty 2>/dev/null || echo unknown))
DEVKITPRO            ?= /opt/devkitpro
TOOLS                 = $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
CC                    = $(TOOLS)gcc
CXX                   = $(TOOLS)g++
ELF2NSO               = $(DEVKITPRO)/tools/bin/elf2nso
HOSTCC               ?= gcc
HOSTCXX              ?= g++

PROGRAM_ID            = 0400486024DEC000
BUILD_IDS             = 33FA6C2C23848282A77E8B88A0A93F4887C55920 E0F3CCFAF50065AE4EA01EB5AEB13B1A45DA3348
SUBSDK                = subsdk9
NAME                  = sloperinaGZ

SRCDIR                = src
HOSTDIR               = src/host
TESTDIR               = tests
LDSCRIPT              = lib/ootgz.ld
OBJDIR                = obj
BINDIR                = bin
DISTDIR               = dist

OPTIONS              ?=

ARCHFLAGS             = -march=armv8-a+crc+crypto -mtune=cortex-a78 -mtp=soft -fPIC
COMMON_FLAGS          = -O2 -g -Wall -Wextra -Wno-unused-parameter $(ARCHFLAGS) \
                        -fvisibility=hidden -ffunction-sections -fdata-sections \
                        -fno-asynchronous-unwind-tables -fno-unwind-tables \
                        -fno-stack-protector -fno-plt -fno-common \
                        -I$(SRCDIR) -I$(OBJDIR) \
                        -DPACKAGE_VERSION='"$(PACKAGE_VERSION)"' $(addprefix -D,$(OPTIONS))
CFLAGS                = -std=gnu11 $(COMMON_FLAGS)
CXXFLAGS              = -std=c++23 $(COMMON_FLAGS) \
                        -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit
ASFLAGS               = $(ARCHFLAGS)
LDFLAGS               = -shared -nostdlib -nostartfiles -T $(LDSCRIPT) \
                        -Wl,--gc-sections -Wl,-z,text -Wl,-z,max-page-size=0x1000 \
                        -Wl,--hash-style=sysv -Wl,-Bsymbolic -Wl,--build-id=sha1 \
                        -Wl,-init=ootgz_module_init -Wl,--exclude-libs=ALL
LDLIBS                = -lgcc

HOST_CXXFLAGS         = -std=c++23 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I$(SRCDIR)

NSO_DIRS              = platform game render app features
CXXSRC                = $(foreach d,$(NSO_DIRS),$(wildcard $(SRCDIR)/$(d)/*.cpp) $(wildcard $(SRCDIR)/$(d)/*/*.cpp))
CSRC                  = $(SRCDIR)/third_party/zstd_decompress.c $(wildcard $(SRCDIR)/game/generated/*.c)
SSRC                  = $(wildcard $(SRCDIR)/platform/*.S)
HDRS                  = $(wildcard $(SRCDIR)/*/*.hpp) $(wildcard $(SRCDIR)/*/*/*.hpp) $(wildcard $(SRCDIR)/game/generated/*.h)

OBJS                  = $(patsubst $(SRCDIR)/%.S,$(OBJDIR)/%.o,$(SSRC)) \
                        $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(CSRC)) \
                        $(patsubst $(SRCDIR)/%.cpp,$(OBJDIR)/%.o,$(CXXSRC))

PATCHES               = $(addprefix $(BINDIR)/,$(addsuffix .ips,$(BUILD_IDS)))
TEST_SRCS             = $(wildcard $(TESTDIR)/test_*.cpp)
TEST_BINS             = $(patsubst $(TESTDIR)/%.cpp,$(OBJDIR)/tests/%,$(TEST_SRCS))

all: $(BINDIR)/$(SUBSDK) $(PATCHES)

patches: $(PATCHES)

$(OBJDIR)/build_info.hpp: VERSION FORCE
	@mkdir -p $(@D)
	@d=$$(LC_ALL=C date +%-d); \
	case $$d in 11|12|13) o=th;; *1) o=st;; *2) o=nd;; *3) o=rd;; *) o=th;; esac; \
	{ printf '#pragma once\n'; \
	  printf 'inline constexpr const char* kBuildWhen = "%s%s %s";\n' "$$d" "$$o" "$$(LC_ALL=C date +'%B, %Y')"; \
	  printf 'inline constexpr const char* kBuildVersion = "%s";\n' "$(PACKAGE_VERSION)"; } > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp
FORCE:

$(OBJDIR)/%.o: $(SRCDIR)/%.cpp $(HDRS) $(OBJDIR)/build_info.hpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJDIR)/third_party/%.o: $(SRCDIR)/third_party/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(SRCDIR)/third_party -include $(SRCDIR)/third_party/zstd_shim.h -c $< -o $@

$(OBJDIR)/game/generated/%.o: $(SRCDIR)/game/generated/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.o: $(SRCDIR)/%.S
	@mkdir -p $(@D)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BINDIR)/ootgz.elf: $(OBJS) $(LDSCRIPT) | $(BINDIR)
	$(CXX) $(ARCHFLAGS) $(LDFLAGS) -o $@ $(filter %.o,$^) $(LDLIBS)
	@# Reject non-empty .init_array (all globals must be constinit + explicit init()).
	@init_sz=$$($(TOOLS)readelf -S -W $@ | awk '$$2==".init_array" {print $$6}'); \
	if [ -n "$$init_sz" ] && [ "$$((0x$$init_sz))" -ne 0 ]; then \
	  echo "error: non-empty .init_array (0x$$init_sz bytes) — use constinit + explicit init()"; \
	  rm -f $@; exit 1; \
	fi
	@# Reject undefined symbols the game's loader cannot resolve.
	@missing=$$($(TOOLS)readelf --dyn-syms -W $@ | awk '$$7=="UND" && $$8!="" {print $$8}' | LC_ALL=C sort -u | LC_ALL=C comm -23 - lib/imports.txt); \
	if [ -n "$$missing" ]; then echo "error: not defined, and not a known import (lib/imports.txt):"; echo "$$missing"; rm -f $@; exit 1; fi

$(BINDIR)/$(SUBSDK): $(BINDIR)/ootgz.elf
	$(ELF2NSO) $< $@

$(OBJDIR)/host/mkips: $(HOSTDIR)/mkips.cpp $(SRCDIR)/game/builds.hpp $(SRCDIR)/game/build_info.hpp $(SRCDIR)/game/patch_abi.hpp $(SRCDIR)/core/binary.hpp $(SRCDIR)/core/types.hpp
	@mkdir -p $(@D)
	$(HOSTCXX) $(HOST_CXXFLAGS) -o $@ $<

$(PATCHES): $(OBJDIR)/host/mkips | $(BINDIR)
	$(OBJDIR)/host/mkips $@

$(OBJDIR)/host/nativepreview: $(HOSTDIR)/nativepreview.cpp $(HOSTDIR)/native_ui.cpp $(SRCDIR)/render/cpu_ui.cpp $(HDRS)
	@mkdir -p $(@D)
	$(HOSTCXX) $(HOST_CXXFLAGS) -o $@ $(HOSTDIR)/nativepreview.cpp $(HOSTDIR)/native_ui.cpp $(SRCDIR)/render/cpu_ui.cpp

nativepreview: $(OBJDIR)/host/nativepreview
	$(OBJDIR)/host/nativepreview $(OBJDIR)/host/nativepreview.ppm

HOST_LIB_SRCS         = $(SRCDIR)/platform/sd_ipc.cpp $(SRCDIR)/app/binds.cpp $(SRCDIR)/app/settings.cpp $(SRCDIR)/app/job_queue.cpp \
                        $(SRCDIR)/app/lang.cpp $(SRCDIR)/app/remote.cpp $(SRCDIR)/app/remote_game.cpp \
                        $(SRCDIR)/app/remote_menu.cpp $(SRCDIR)/app/remote_debug.cpp $(SRCDIR)/app/ui/menu.cpp \
                        $(SRCDIR)/app/ui/osk.cpp $(SRCDIR)/render/cpu_ui.cpp \
                        $(SRCDIR)/render/overlay3d.cpp $(SRCDIR)/render/ui_shader.cpp \
                        $(SRCDIR)/render/game_font.cpp $(HOSTDIR)/native_ui.cpp \
                        $(SRCDIR)/render/game_image.cpp $(SRCDIR)/render/scene_depth.cpp \
                        $(SRCDIR)/game/env.cpp $(SRCDIR)/game/gamedata.cpp \
                        $(SRCDIR)/game/link.cpp $(SRCDIR)/game/actors.cpp $(SRCDIR)/game/world.cpp \
                        $(SRCDIR)/game/camera.cpp $(SRCDIR)/game/events.cpp \
                        $(SRCDIR)/game/phive.cpp $(SRCDIR)/game/pouch.cpp \
                        $(SRCDIR)/game/pause_mgr.cpp \
                        $(SRCDIR)/game/nav_state.cpp $(SRCDIR)/game/game_patch.cpp \
                        $(SRCDIR)/game/astc.cpp \
                        $(SRCDIR)/game/safety_mgr.cpp $(SRCDIR)/features/registry.cpp \
                        $(SRCDIR)/features/debug/freecam.cpp $(SRCDIR)/features/debug/placer.cpp \
                        $(SRCDIR)/features/debug/actors_menu.cpp $(SRCDIR)/features/debug/memview.cpp \
                        $(SRCDIR)/features/debug/flaglog.cpp $(SRCDIR)/features/debug/frametrace.cpp \
                        $(SRCDIR)/features/debug/physdump.cpp $(SRCDIR)/features/debug/divetest.cpp \
                        $(SRCDIR)/features/debug/cuccotest.cpp $(SRCDIR)/features/debug/debuginfo.cpp \
                        $(SRCDIR)/features/link/cheats.cpp $(SRCDIR)/features/link/link_menu.cpp \
                        $(SRCDIR)/features/link/lock.cpp $(SRCDIR)/features/link/position.cpp \
                        $(SRCDIR)/features/link/levitate.cpp $(SRCDIR)/features/link/age.cpp \
                        $(SRCDIR)/features/link/remake.cpp \
                        $(SRCDIR)/features/link/tpose.cpp $(SRCDIR)/features/link/title.cpp \
                        $(SRCDIR)/features/link/ragdoll.cpp $(SRCDIR)/features/link/hsstore.cpp \
                        $(SRCDIR)/features/link/lank.cpp \
                        $(SRCDIR)/features/saves/memfile.cpp $(SRCDIR)/features/saves/memfile_szm.cpp \
                        $(SRCDIR)/features/saves/memfile_actors.cpp $(SRCDIR)/features/saves/memfile_camera.cpp \
                        $(SRCDIR)/features/saves/memfile_browser.cpp \
                        $(SRCDIR)/features/saves/savebackup.cpp \
                        $(SRCDIR)/features/scene/warp.cpp $(SRCDIR)/features/scene/quests.cpp \
                        $(SRCDIR)/features/scene/eventskip.cpp $(SRCDIR)/features/scene/timeofday.cpp \
                        $(SRCDIR)/features/views/watches.cpp $(SRCDIR)/features/views/markers.cpp \
                        $(SRCDIR)/features/views/enemyhp.cpp $(SRCDIR)/features/views/airwall.cpp \
                        $(SRCDIR)/features/views/voidmap.cpp $(SRCDIR)/features/views/hitview.cpp \
                        $(SRCDIR)/features/views/interactview.cpp $(SRCDIR)/features/views/guardview.cpp \
                        $(SRCDIR)/features/views/savepos.cpp $(SRCDIR)/features/views/drownview.cpp $(SRCDIR)/features/views/trail.cpp \
                        $(TESTDIR)/fakes/host_stubs.cpp
HOST_GEN_SRCS         = $(wildcard $(SRCDIR)/game/generated/*.c)
HOST_LIB_OBJS         = $(patsubst %.cpp,$(OBJDIR)/host_lib/%.o,$(HOST_LIB_SRCS)) \
                        $(patsubst %.c,$(OBJDIR)/host_lib/%.o,$(HOST_GEN_SRCS))
.SECONDARY: $(HOST_LIB_OBJS)

$(OBJDIR)/host_lib/%.o: %.c $(HDRS)
	@mkdir -p $(@D)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -I$(SRCDIR) -c $< -o $@

$(OBJDIR)/host_lib/%.o: %.cpp $(HDRS)
	@mkdir -p $(@D)
	$(HOSTCXX) $(HOST_CXXFLAGS) -I$(TESTDIR) -c $< -o $@

$(OBJDIR)/tests/%: $(TESTDIR)/%.cpp $(HOST_LIB_OBJS) $(HDRS)
	@mkdir -p $(@D)
	$(HOSTCXX) $(HOST_CXXFLAGS) -I$(TESTDIR) -o $@ $< $(HOST_LIB_OBJS)

# Switch-only units (render/gpu/, nvn_hook, runtime, platform/ Horizon glue) are not linked into the
# host tests; syntax-check them on host so `make test` still catches broken includes/signatures.
NSO_ONLY_SRCS         = $(filter-out $(HOST_LIB_SRCS),$(CXXSRC))
NSO_SYNTAX_STAMPS     = $(patsubst $(SRCDIR)/%.cpp,$(OBJDIR)/host_syntax/%.ok,$(NSO_ONLY_SRCS))

$(OBJDIR)/host_syntax/%.ok: $(SRCDIR)/%.cpp $(HDRS) $(OBJDIR)/build_info.hpp
	@mkdir -p $(@D)
	$(HOSTCXX) $(HOST_CXXFLAGS) -I$(OBJDIR) -fsyntax-only $< && touch $@

syntax-check: $(NSO_SYNTAX_STAMPS)

test: $(NSO_SYNTAX_STAMPS) $(TEST_BINS)
	@for t in $(TEST_BINS); do echo "=== $$t ==="; $$t || exit 1; done

$(OBJDIR) $(BINDIR):
	mkdir -p $@

dist: all
	rm -rf $(DISTDIR)
	mkdir -p $(DISTDIR)/atmosphere/contents/$(PROGRAM_ID)/exefs \
	         $(DISTDIR)/atmosphere/exefs_patches/$(NAME) \
	         $(DISTDIR)/lichii/load/$(PROGRAM_ID)/$(NAME)/exefs $(DISTDIR)/exefs \
	         $(DISTDIR)/console/exefs
	cp $(BINDIR)/$(SUBSDK) $(DISTDIR)/atmosphere/contents/$(PROGRAM_ID)/exefs/
	cp $(PATCHES) $(DISTDIR)/atmosphere/exefs_patches/$(NAME)/
	cp $(BINDIR)/$(SUBSDK) $(PATCHES) $(DISTDIR)/lichii/load/$(PROGRAM_ID)/$(NAME)/exefs/
	cp $(BINDIR)/$(SUBSDK) $(PATCHES) $(DISTDIR)/exefs/
	cp $(BINDIR)/$(SUBSDK) $(DISTDIR)/console/exefs/subsdk1
	cp $(PATCHES) $(DISTDIR)/console/exefs/
	mkdir -p $(DISTDIR)/sd/$(NAME)/lang && cp lang/template.json $(DISTDIR)/sd/$(NAME)/lang/

clean:
	rm -rf $(OBJDIR) $(BINDIR) $(DISTDIR)

.PHONY: all patches test syntax-check nativepreview dist clean FORCE
