# PS5 Cooling & System Center - Pro — advanced cooling & thermal management for PlayStation 5.
#
#   make                       build PS5_Cooling_Center.elf
#   make deploy PS5_HOST=<ip>  build and send it to elfldr
#   make clean
#
# Requires the ps5-payload-sdk; point PS5_PAYLOAD_SDK at your checkout:
#   export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk

PS5_HOST ?= ps5
PS5_PORT ?= 9021

empty :=
space := $(empty) $(empty)
PS5_PAYLOAD_SDK_ESC := $(subst $(space),\ ,$(PS5_PAYLOAD_SDK))

ifndef PS5_PAYLOAD_SDK
    $(error PS5_PAYLOAD_SDK is undefined — export it to your SDK directory)
endif
include $(PS5_PAYLOAD_SDK_ESC)/toolchain/prospero.mk

PYTHON ?= python3

# The SDK decides which firmware the app can start on. Its start-up code
# (crt1.o) holds the kernel offsets of every firmware it knows, and before
# main() it refuses one it does not: with v0.41, which stops at 13.40, an app on
# a console with 13.60 never gets going and writes no line anywhere. The case
# for 13.60 came with v0.42, 14.00 and 14.10 with v0.45, 14.20 and 14.22 with v0.50, 14.23 and 14.40 with v0.52
# (EchoStretch/sdk, a fork of ps5-payload-dev/sdk), 14.42 with the start-up code of ps5-payload-dev/sdk, commit dfcd88c5 (23.12.2026; no
# release has it yet). This project builds with v0.52 plus that start-up code (docs/ENTWICKLUNG.md). The build checks
# the SDK before it starts (tools/check_sdk_firmware.py) and the ELF after it
# is linked, and stops when a firmware named here has no case. FW_NEED= (empty)
# switches the check off, for building with an older SDK on purpose; naming
# fewer firmwares keeps it for those.
FW_NEED ?= 01.00 02.70 03.21 04.03 04.51 05.50 06.50 07.61 08.60 09.60 10.60 11.60 12.00 12.70 13.00 13.20 13.40 13.60 14.00 14.10 14.20 14.22 14.23 14.40 14.42

BUILD_DATE_CMD := $(PYTHON) tools/build_date.py
VERSION_CMD := $(PYTHON) tools/read_version.py

BUILD_DATE ?= $(shell $(BUILD_DATE_CMD))
VERSION := $(shell $(VERSION_CMD))

BIN := PS5_Cooling_Center.elf

SRCS := src/main.c
SRCS += src/http.c
SRCS += src/api.c
SRCS += src/config.c
SRCS += src/platform.c
SRCS += src/fan.c
SRCS += src/fanguard.c
SRCS += src/fantrace.c
SRCS += src/tile.c
SRCS += src/emucat.c src/emuzip.c src/emustore.c
SRCS += src/archive.c src/arcstream.c
SRCS += src/smbvol.c src/ftpvol.c src/davvol.c
SRCS += src/log.c
SRCS += src/regstats.c
SRCS += src/chanlog.c
SRCS += src/thermalog.c
SRCS += src/clocks.c
SRCS += src/sysinfo.c
SRCS += src/notify.c
SRCS += src/gamestate.c
SRCS += src/history.c
SRCS += src/procmgr.c
SRCS += src/payloads.c
SRCS += src/payprofiles.c
SRCS += src/netdisp.c
SRCS += src/power.c
SRCS += src/dualsense.c
SRCS += src/probe.c
SRCS += src/dynsym.c
SRCS += src/profile.c
SRCS += src/account.c
SRCS += src/sony_api_lock.c
SRCS += src/micbutton.c
SRCS += src/telemetry.c
SRCS += src/sqlite_ro.c
SRCS += src/library.c
SRCS += src/gamecopy.c
SRCS += src/gamemove.c
SRCS += src/gamedelete.c
SRCS += src/origafter.c
SRCS += src/filemgr.c
SRCS += src/ntfsvol.c
SRCS += src/assets.c
SRCS += src/imgread.c
SRCS += src/imgedit.c
SRCS += src/imgundo.c
SRCS += src/imgsearch.c
SRCS += src/sandboxrest.c
SRCS += src/smp.c
SRCS += src/gameconvert.c
SRCS += src/conv_exfat.c
SRCS += src/conv_pfs.c
SRCS += src/conv_ufs2.c
SRCS += src/checkfile.c
SRCS += src/iopolicy.c
SRCS += src/powerguard.c
SRCS += src/klog.c
SRCS += src/playtime.c
SRCS += src/coolsuggest.c
SRCS += src/savebackup.c
SRCS += src/savesfo.c
SRCS += src/savezip.c
SRCS += src/chives.c
SRCS += src/savemnt.c
SRCS += src/savexport.c
SRCS += src/savedb.c
SRCS += src/saveimport.c
SRCS += src/klogfiles.c
SRCS += src/backdrops.c
SRCS += src/usbeject.c
SRCS += src/usbipmi.c
SRCS += src/drivegate.c
SRCS += src/fskind.c
SRCS += src/drivetemp.c
SRCS += src/driveholders.c
SRCS += src/ejectmark.c
SRCS += src/instlock.c
SRCS += src/jobreg.c
SRCS += src/cvname.c src/cvpack.c
SRCS += src/convqueue.c
SRCS += src/smpremount.c
SRCS += src/smphold.c src/bgpause.c src/webfull.c
SRCS += src/mounters.c
SRCS += src/fpkgdup.c
SRCS += src/indexlimit.c
SRCS += src/libcache.c
SRCS += src/pkgparse.c
SRCS += src/pkgscan.c
SRCS += src/pkgsplit.c
SRCS += src/pkgstream.c
SRCS += src/pkginstall.c
SRCS += src/pkglive.c
SRCS += src/pkgqueue.c
SRCS += src/jobhist.c
SRCS += src/reqstats.c
SRCS += src/amprindex.c
SRCS += src/imgjob.c
SRCS += src/amprlib.c src/amprng.c src/smpcfg.c
SRCS += src/lz4cfg.c src/lz4pack.c src/zstdpack.c src/blobz.c src/fsign.c src/lhttp.c src/tilekeep.c src/kraken.c src/dumpforge.c
SRCS += src/trace.c src/plugins.c
SRCS += src/ps4old.c
SRCS += src/qr.c
SRCS += src/dupimg.c
SRCS += src/upd_http.c src/upd_dns.c
SRCS += src/disc.c
SRCS += src/paystore.c
SRCS += src/selfupdate.c src/selfcopies.c
SRCS += src/dump_lib.c
SRCS += src/dump_job.c
SRCS += src/dump_unpkg.c src/dump_ps4.c src/dump_image.c
SRCS += src/dump_self.c src/dump_fself.c src/dump_backport.c src/dump_queue.c

# ⚠ Die Kopfdateien gehören in die Abhängigkeiten.
#
# Ohne sie hielt make das Programm für aktuell, sobald nur ein Header geändert
# wurde — und kopierte beim Release-Ziel stillschweigend die *alte* Binärdatei
# in den neuen Ordner. Am 02.08.2026 genau so passiert: Zwischen 1.32.0 und
# 1.32.1 änderte sich allein die Versionsnummer in ps5tm.h, also keine einzige
# .c-Datei. Der Ordner hieß v1.32.1, das ELF darin meldete 1.32.0, und die
# Ursache wurde zuerst auf der Konsole gesucht.
#
# Ein Wildcard reicht: Bei zwei Dutzend Dateien kostet ein unnötiger
# Neuübersetzung Sekunden, eine ausgelieferte falsche Binärdatei kostet mehr.
#
# Eingebundene Dateien, die keine .h sind, gehören dazu: conv_exfat.c bindet
# src/conv_exfat_upcase.inc ein, und eine Änderung allein an dieser Tabelle
# endete in "Nothing to be done" — mit der alten Tabelle im ELF und im Release.
# Dasselbe gilt für die Kopfdateien der mitgelieferten Bibliotheken; für ihre
# eigenen Objekte stehen sie bei den Regeln weiter unten.
DEFLATE_HDRS := $(wildcard src/third_party/libdeflate/*.h \
                src/third_party/libdeflate/lib/*.h \
                src/third_party/libdeflate/lib/x86/*.h)
HDRS := $(wildcard src/*.h) $(wildcard src/*.inc) \
        $(wildcard src/third_party/*.h) $(DEFLATE_HDRS) $(wildcard src/third_party/lz4/*.h) \
        $(wildcard src/third_party/ntfsb/*.h)         $(wildcard src/third_party/monocypher/*.h) $(wildcard src/third_party/miniz/*.h)

GEN_SRCS := gen/assets.c
GEN_SRCS += gen/tile_pkg.c
GEN_SRCS += gen/tile_files.c
GEN_SRCS += gen/pkginst_blob.c
GEN_SRCS += gen/ampr_emu_blob.c
GEN_SRCS += gen/playgo_blob.c
GEN_SRCS += gen/dlc_blob.c
GEN_SRCS += gen/lz4prof_blob.c
GEN_SRCS += gen/npfakesignin_blob.c
GEN_SRCS += gen/dumpforge_blob.c
GEN_SRCS += gen/kraken_blob.c
GEN_SRCS += gen/bgpause_blob.c

# The home-screen tile as a folder: param.json, icon and pictures from
# tile/sce_sys, about 1.7 MB. The app writes them to /user/app/<id>/sce_sys and
# has the system register the folder (src/tile.c) — the way the other launcher
# tiles on a console are made, and the reason one ELF is enough. Everything in
# that folder lies in the app's memory for as long as it runs, so
# tools/gen_tile_files.py refuses more than 4 MB; see the package note below.
TILE_FILES := $(wildcard tile/sce_sys/*)

# The tile package is NOT embedded in the app by default.
#
# It was, briefly, so that a single payload could do everything. That cost
# 10.5 MB of resident image, and on the console the remaining heap was too
# small to serve a single HTTP request: the port opened, every connection was
# accepted and immediately dropped. The fan kept working, which made it look
# like a networking fault rather than an allocation one.
#
# Since the folder way works (see above) no separate installer and no package
# ship any more (19.10.2026): the release is the app, the starter tile and the
# LIESMICH. The app still installs a tile from a package it finds on disk or is
# given in the web UI, as a fallback.
#
#   make                      the app, ~9 MB (web UI, converters, libraries)
#   make TILE_PKG=pkg/out/x.pkg   embeds a package anyway
TILE_PKG ?=

# The install helper (src/helper/pkginst_helper.c): a program of its own, which the app hands to the payload loader for
# one installation and which makes the call into the system's install library in its own process (src/pkginstall.c has
# the reasons). It is built as an ELF here and put into the app as a byte array (tools/gen_blob.py), about 80 KB.
# -lSceIpmi is what the SDK's own install_app sample links beside AppInstUtil: without that service
# sceAppInstUtilInitialize() blocks for good.
PKGI_HELPER_ELF := gen/pkginst_helper.elf
PKGI_HELPER_LIBS := -lpthread -lSceNetCtl -lSceUserService -lSceSystemService -lSceIpmi -lSceAppInstUtil -lSceNet

# The background-pause helper (src/helper/bgpause_helper.c): a program of its own that the app hands to the payload loader for one
# call into the system's LNC service (sceLncUtilSuspendApp). Never made in the app's own process: an LNC call from there killed the
# app within seconds whenever a game ran (gamestate.c), and in a helper that dies the app only loses one pause.
BGP_HELPER_ELF := gen/bgpause_helper.elf
BGP_HELPER_LIBS := -lkernel_sys -lSceSystemService -lSceUserService

# cJSON is built separately: upstream trips several of our warning flags.
CJSON_OBJ := gen/cJSON.o

# SQLite 3.54.1 (public domain) for the entry of an imported save in the console's save database (savedb.c). Built separately like cJSON:
# the amalgamation's warnings must not trip -Werror. One thread at a time (the import job), no WAL (the console's file is a rollback-journal one).
SQLITE_OBJ := gen/sqlite3.o

# libdeflate 1.27 (MIT) for compressing and checking .ffpfsc images
# (conv_pfs.c). Built separately like cJSON, and at -O2: it is the one place
# where the app's speed is the user's waiting time. It replaced zlib on
# 29.09.2026 — same streams, two to three times the speed. crc32.c is the one
# file of this copy that is not upstream's: the entry point libdeflate_crc32()
# was left out when the copy was cut down, and was written again on the pattern
# of adler32.c (03.10.2026), over upstream's own tables and PCLMULQDQ routines.
DEFLATE_SRCS := $(addprefix src/third_party/libdeflate/lib/,adler32.c crc32.c \
                deflate_compress.c deflate_decompress.c zlib_compress.c \
                zlib_decompress.c utils.c x86/cpu_features.c)
DEFLATE_OBJS := $(patsubst src/third_party/libdeflate/lib/%.c,gen/libdeflate/%.o,$(DEFLATE_SRCS))

# LZ4 1.12.0 (BSD-2-Clause) for the asset packs (lz4pack.c): the compressor and the decoder, built at -O2 like libdeflate.
LZ4_OBJS := gen/lz4/lz4.o gen/lz4/lz4hc.o

# The NTFS driver of PS5-NTFS-BROWSER 1.4.0 (abcde6543, GPL-3.0-or-later) for NTFS sticks in the file manager (ntfsvol.c, fm_ntfs.inc,
# 23.11.2026). Hardened and sped up by this app (src/third_party/ntfsb/ORIGIN.md); it builds clean with the app's warnings, at -O2 because copying speed is the person's waiting time.
NTFSB_OBJS := gen/ntfsb/ntfs.o gen/ntfsb/ntfs_write.o gen/ntfsb/bdev.o gen/ntfsb/part.o gen/ntfsb/utf.o
NTFSB_HDRS := $(wildcard src/third_party/ntfsb/*.h)
LZ4_HDRS := $(wildcard src/third_party/lz4/*.h)

# zstd 1.6.0 (BSD-3-Clause; 1.5.7 until 24.11.2026) for the zstd asset packs (zstdpack.c, 06.11.2026): the compressor makes the frames, the decoder reads them
# back for the check and the unpacking. Single-threaded (the app runs its own pool), without the assembly decoder, without legacy
# formats and error strings; built at -O2 like libdeflate and lz4, because packing speed is the person's waiting time.
ZSTD_DIR  := src/third_party/zstd/lib
ZSTD_SRCS := $(addprefix $(ZSTD_DIR)/common/,debug.c entropy_common.c error_private.c fse_decompress.c xxhash.c zstd_common.c)              $(addprefix $(ZSTD_DIR)/compress/,fse_compress.c hist.c huf_compress.c zstd_compress.c zstd_compress_literals.c                 zstd_compress_sequences.c zstd_compress_superblock.c zstd_double_fast.c zstd_fast.c zstd_lazy.c zstd_ldm.c zstd_opt.c                 zstd_preSplit.c)              $(addprefix $(ZSTD_DIR)/decompress/,huf_decompress.c zstd_ddict.c zstd_decompress.c zstd_decompress_block.c)
ZSTD_OBJS := $(patsubst $(ZSTD_DIR)/%.c,gen/zstd/%.o,$(ZSTD_SRCS))
ZSTD_HDRS := $(wildcard $(ZSTD_DIR)/*.h $(ZSTD_DIR)/*/*.h)

# The "Emulatoren" area (09.12.2026): Monocypher 4 (BSD-2-Clause/CC0) checks the Ed25519 signature of the catalog (emucat.c), miniz's inflate
# (MIT) reads deflated archives as a stream (emuzip.c). Both taken from the sources of ProsperoStore (src/third_party/*/ORIGIN.md).
EMU_OBJS := gen/emu/monocypher.o gen/emu/monocypher-ed25519.o gen/emu/miniz_tinfl.o
# ZIP and 7z for the file manager (21.12.2026): the decoders of 7-Zip's C sources, public domain (src/third_party/lzma/ORIGIN.md)
LZMA_OBJS := $(patsubst src/third_party/lzma/%.c,gen/lzma/%.o,$(wildcard src/third_party/lzma/*.c))
# Network shares for the file manager (21.12.2026): libsmb2 6.1.0 (LGPL-2.1-or-later) with BFpilot's additions (src/third_party/libsmb2/ORIGIN.md)
SMB2_DIR  := src/third_party/libsmb2
SMB2_OBJS := $(patsubst $(SMB2_DIR)/lib/%.c,gen/smb2/%.o,$(wildcard $(SMB2_DIR)/lib/*.c))
MINIZ_DEFS := -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME

# BearSSL 0.6 (MIT) for the game updates (upd_http.c): TLS to Sony's download servers, the DNS-over-HTTPS resolvers and the patch
# history sites. Built at -O2 into an archive, so the link takes only the parts the app uses.
BSSL_DIR  := src/third_party/bearssl
BSSL_SRCS := $(wildcard $(BSSL_DIR)/src/*.c $(BSSL_DIR)/src/*/*.c)
BSSL_OBJS := $(patsubst $(BSSL_DIR)/src/%.c,gen/bearssl/%.o,$(BSSL_SRCS))
BSSL_LIB  := gen/libbearssl.a

# SHA-256 is the other hot loop: it hashes every byte of a backup when that is
# read back (checkfile.c). At -Os the compiler leaves its rounds rolled up.
FAST_SRCS := src/sha256.c
FAST_OBJS := $(patsubst src/%.c,gen/fast/%.o,$(FAST_SRCS))

# web/img and web/avatars too: replacing only a picture left gen/assets.c "up to
# date", and the ELF quietly shipped the old one (25.09.2026, the new app mark).
# The avatars are the 30 built-in profile pictures (tools/build_avatars.py);
# they are the largest part of the web UI, about 1.4 MB.
# web/lang holds the dictionaries of the interface languages (07.10.2026); a changed
# translation alone has to rebuild the ELF as well.
WEB_FILES := $(wildcard web/*) $(wildcard web/img/*) $(wildcard web/avatars/*) $(wildcard web/avatars/t/*) $(wildcard web/lang/*) $(wildcard web/credits/*)

CFLAGS := -Os -Wall -Wextra -Werror -Isrc -Isrc/third_party -Igen
CFLAGS += -ffunction-sections -fdata-sections
CFLAGS += -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident
# stack canaries in functions with arrays or taken addresses (audit 11.11.2026, F-17); __stack_chk_fail comes from the SDK's libkernel
CFLAGS += -fstack-protector-strong
CFLAGS += -DPS5TM_BUILD=$(BUILD_DATE)
CFLAGS += $(EXTRA_CFLAGS)

LDFLAGS := -Wl,--gc-sections

# -lSceIpmi is what the SDK's own install_app sample links alongside
# AppInstUtil, and IPMI is exactly the service whose absence makes
# sceAppInstUtilInitialize() block forever. It was missing here.
LDADD := -lkernel_sys -lSceSystemService -lSceUserService
LDADD += -lSceIpmi -lSceAppInstUtil
# Without this libSceNetCtl is never loaded and every network field stays
# empty — dlsym cannot search a module that is not there. ps5debug-NG links
# the same module and runs on FW 12.00, so it is safe in NEEDED.
LDADD += -lSceNetCtl
# Same reasoning for the controller. dualsense.c looked its four functions up
# with dlsym by name, which cannot work — Sony's modules export by NID — and
# libScePad was not linked at all, so the pointers stayed null and the battery
# reported "no controller" for the whole life of the feature. Confirmed on
# 01.08.2026 while a game was being played with that controller.
LDADD += -lScePad
# Drive traffic counters and the console name, read from the registry. offact
# links the same module and runs on FW 12.00. Read-only use — see regstats.c.
LDADD += -lSceRegMgr
# The shell's own helper, which closes the console's browser after a start
# from it (library.c). The SDK has no stub for it, so one is built below; the
# module itself sits in /system_ex/common_ex/lib, which the SDK's loader
# searches. Loaded at start on FW 12.00 by a test payload, 29.09.2026.
SHELLUI_STUB := gen/stubs/libSceShellUIUtil.so
LDADD += -Lgen/stubs -lSceShellUIUtil

all: $(BIN)

gen:
	mkdir -p gen

# --no-pie: the compiler driver asks for a position-independent executable,
# which a shared object cannot be. -nodefaultlibs keeps libc and friends out
# of the stub's own NEEDED list.
# Das Makefile selbst gehört zu den Voraussetzungen jeder Datei, die seine
# Flags und Bibliotheken in sich trägt: Eine Änderung an CFLAGS oder LDADD löste
# sonst keine Neuübersetzung aus ("Nothing to be done"), das ELF blieb das alte.
$(SHELLUI_STUB): src/stubs/libSceShellUIUtil.c Makefile gen/sdk.stamp | gen
	mkdir -p gen/stubs
	$(CC) -shared -fPIC -nodefaultlibs -Wl,--no-pie \
	    -Wl,-soname,libSceShellUIUtil.sprx -o $@ $<

gen/assets.c: $(WEB_FILES) tools/gen_assets.py | gen
	$(PYTHON) tools/gen_assets.py $@ web

# Ein Dateiname sagt nicht, WELCHES Paket gemeint ist und was darin steht, also
# genügt "gen/tile_pkg.c ist neuer als TILE_PKG" nicht: Nach einem einzigen
# `make TILE_PKG=x.pkg` fand ein schlichtes `make` die Datei aktuell und ließ
# das Paket still eingebettet — genau das 10-MB-Abbild, vor dem der Kommentar
# oben warnt. Die Marke hält fest, welches Paket gewählt ist und seine
# Prüfsumme. Ihr Rezept läuft jedes Mal (FORCE) und schreibt sie nur dann neu,
# wenn sich das geändert hat; gen/tile_pkg.c wird also genau dann neu erzeugt,
# wenn sich die Wahl oder der Inhalt ändert.
gen/tile_pkg.stamp: FORCE | gen
	@sum=none; \
	 if [ -n '$(TILE_PKG)' ]; then \
	   sum=$$(cksum < '$(TILE_PKG)' 2>/dev/null) || sum="unlesbar-$$(date +%s)"; \
	 fi; \
	 new="pkg=$(TILE_PKG) sum=$$sum"; \
	 [ "$$(cat $@ 2>/dev/null)" = "$$new" ] || printf '%s\n' "$$new" > $@

$(PKGI_HELPER_ELF): src/helper/pkginst_helper.c src/pkginst_ipc.h Makefile gen/sdk.stamp | gen
	$(CC) -Os -Wall -Wextra -Werror -Isrc -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -DPKGI_BUILD=$(BUILD_DATE) $(LDFLAGS) -o $@ src/helper/pkginst_helper.c $(PKGI_HELPER_LIBS)
	"$(PS5_PAYLOAD_SDK)/bin/prospero-strip" --strip-all $@
	@$(PYTHON) tools/check_sdk_firmware.py elf $@ $(FW_NEED) >/dev/null || { rm -f $@; exit 1; }

# The mark stands in the image once, followed by the dots the app writes its token over: the build checks it.
gen/pkginst_blob.c: $(PKGI_HELPER_ELF) tools/gen_blob.py | gen
	$(PYTHON) tools/gen_blob.py $@ $(PKGI_HELPER_ELF) ps5tm_pkginst_helper PS5CC-PKGI-TOKEN:

# Built with the plain flags of the test program that ran (17.11.2026): with -fno-asynchronous-unwind-tables the linker left out .eh_frame and
# put the second segment right behind the code (0x68b0, not on a page): the payload loader then took the code's page over and the helper
# died with a SIGSEGV on its first instruction there. tools/check_elf_pages.py keeps such an ELF from ever being embedded.
$(BGP_HELPER_ELF): src/helper/bgpause_helper.c Makefile gen/sdk.stamp tools/check_elf_pages.py | gen
	$(CC) -Os -Wall -Wextra -Werror $(LDFLAGS) -o $@ src/helper/bgpause_helper.c $(BGP_HELPER_LIBS)
	"$(PS5_PAYLOAD_SDK)/bin/prospero-strip" --strip-all $@
	@$(PYTHON) tools/check_elf_pages.py $@ || { rm -f $@; exit 1; }
	@$(PYTHON) tools/check_sdk_firmware.py elf $@ $(FW_NEED) >/dev/null || { rm -f $@; exit 1; }

gen/bgpause_blob.c: $(BGP_HELPER_ELF) tools/gen_blob.py | gen
	$(PYTHON) tools/gen_blob.py $@ $(BGP_HELPER_ELF) ps5tm_bgpause_helper

# np-fake-signin (earthonion) — the ELF injected to 127.0.0.1:9021 on "Fake-Anmeldung schreiben".
NPFSI_ELF := third_party/np_fake_signin/np-fake-signin_v1.3.elf
gen/npfakesignin_blob.c: $(NPFSI_ELF) tools/gen_blob.py | gen
	$(PYTHON) tools/gen_blob.py $@ $(NPFSI_ELF) ps5tm_npfakesignin

# Kraken Mount (quer3q, GPL-3.0): the released ELF, started from the page KrakenMount (src/kraken.c) over the loader on 127.0.0.1:9021.
KRAKEN_ELF := third_party/kraken_mount/kraken-mount_v0.6.3.elf   # the release (ORIGIN.md); tools/patch_kraken.py changes six things
# Since v0.2.0 Kraken Mount waits for ShadowMountPlus to end before it mounts anything; this app runs both side by side (as with v0.0.1-beta),
# so one string constant of the program is changed, and since v0.4.1 the port of its listener for ShadowMountPlus's API; besides, its self-update
# address, its fan device, its settings file (config.toml -> appcfg.toml) and since v0.6.0 its NTFS detection (NTFS sticks stay with the app's
# file manager) are changed (tools/patch_kraken.py, six changes; a downloaded newer version gets the same changes in src/kraken.c).
# The ELF is not in Git: before it is built in, its SHA-256 is compared with third_party/kraken_mount/SHA256SUMS (audit F-273).
KRAKEN_PATCHED := gen/kraken-mount-patched.elf
$(KRAKEN_PATCHED): $(KRAKEN_ELF) third_party/kraken_mount/SHA256SUMS tools/patch_kraken.py | gen
	@$(PYTHON) -c "import hashlib,sys; h=hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest(); w=[l.split()[0] for l in open(sys.argv[2]) if l.split()[1:] in (['kraken-mount.elf'],['*kraken-mount.elf'])]; sys.exit(0 if w and w[0]==h else 'Kraken Mount: SHA-256 von '+sys.argv[1]+' passt nicht zu '+sys.argv[2])" $(KRAKEN_ELF) third_party/kraken_mount/SHA256SUMS
	@$(PYTHON) tools/check_sdk_firmware.py elf $(KRAKEN_ELF) $(FW_NEED) >/dev/null   # it brings the start-up code of the SDK it was built with
	$(PYTHON) tools/patch_kraken.py $(KRAKEN_ELF) $@
gen/kraken_blob.c: $(KRAKEN_PATCHED) tools/gen_blob.py | gen
	$(PYTHON) tools/gen_blob.py $@ $(KRAKEN_PATCHED) ps5tm_kraken

# Dump Forge (quer3q, GPL-3.0-or-later): the app's own build of the PS5 program (branch ps4-pkg-trophies-072 of the fork, third_party/dump_forge/ORIGIN.md), 20.7 MiB, with the name of
# the console maker taken out of its texts (tools/patch_dumpforge.py), kept as a zstd frame (level 19, 8.9 MiB) in third_party/dump_forge and put into the app as it is (tools/gen_zstd_blob.py). The app unpacks it in memory at the start of a conversion (src/dumpforge.c); a newer file in the folder of the app wins.
# Made by tools/build-dumpforge-own.sh from the fork; the SHA-256 of the unpacked (patched) program stands in the .sha256 beside the frame.
DF_ZST := third_party/dump_forge/ps5-dump-forge-0.7.2-ps5.elf.zst
gen/dumpforge_blob.c: $(DF_ZST) $(DF_ZST:.zst=.sha256) tools/gen_zstd_blob.py | gen
	$(PYTHON) tools/gen_zstd_blob.py $@ $(DF_ZST) ps5tm_dumpforge_zst

# The APR-EMU versions (third_party/ampr_emu), packed into the app (tools/gen_emu_blob.py, src/amprlib.c).
EMU_FILES := $(wildcard third_party/ampr_emu/libSceAmpr.sprx-*)
gen/ampr_emu_blob.c: $(EMU_FILES) tools/gen_emu_blob.py | gen
	$(PYTHON) tools/gen_emu_blob.py $@ third_party/ampr_emu ampr

# The PlayGo stubs (third_party/playgo), the same way.
PLAYGO_FILES := $(wildcard third_party/playgo/libScePlayGo.sprx-*)
gen/playgo_blob.c: $(PLAYGO_FILES) tools/gen_emu_blob.py | gen
	$(PYTHON) tools/gen_emu_blob.py $@ third_party/playgo playgo

# The DLC modules (third_party/dlc_emu), the same way.
DLC_FILES := $(wildcard third_party/dlc_emu/libSce*.sprx-*)
gen/dlc_blob.c: $(DLC_FILES) tools/gen_emu_blob.py | gen
	$(PYTHON) tools/gen_emu_blob.py $@ third_party/dlc_emu dlc

# The tested LZ4 profiles (third_party/lz4_profiles, from LZ4 Compression 1.5.0), as text (src/imgjob_lz4.inc).
gen/lz4prof_blob.c: $(wildcard third_party/lz4_profiles/*.toml) third_party/lz4_profiles/index.json tools/gen_lz4_profiles.py | gen
	$(PYTHON) tools/gen_lz4_profiles.py $@ third_party/lz4_profiles

gen/tile_pkg.c: $(TILE_PKG) gen/tile_pkg.stamp tools/gen_pkg_blob.py | gen
	$(PYTHON) tools/gen_pkg_blob.py $@ $(TILE_PKG)

# src/tile.c is a prerequisite because the script checks that param.json names
# the title id that file looks for.
gen/tile_files.c: $(TILE_FILES) tools/gen_tile_files.py src/tile.c | gen
	$(PYTHON) tools/gen_tile_files.py $@ tile src/tile.c

$(CJSON_OBJ): src/third_party/cJSON.c src/third_party/cJSON_real.c \
              $(wildcard src/third_party/*.h) Makefile gen/sdk.stamp | gen
	$(CC) -Os -Isrc -Isrc/third_party -ffunction-sections -fdata-sections \
	    -c -o $@ src/third_party/cJSON.c

$(SQLITE_OBJ): src/third_party/sqlite3/sqlite3.c src/third_party/sqlite3/sqlite3.h Makefile gen/sdk.stamp | gen
	$(CC) -Os -Isrc -Isrc/third_party/sqlite3 -ffunction-sections -fdata-sections 	    -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_WAL -w 	    -c -o $@ src/third_party/sqlite3/sqlite3.c

gen/libdeflate/%.o: src/third_party/libdeflate/lib/%.c $(DEFLATE_HDRS) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -ffunction-sections -fdata-sections -c -o $@ $<

gen/zstd/%.o: $(ZSTD_DIR)/%.c $(ZSTD_HDRS) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -Os -w -DZSTD_DISABLE_ASM=1 -DHUF_FORCE_DECOMPRESS_X1=1 -DZSTD_FORCE_DECOMPRESS_SEQUENCES_SHORT=1 -DZSTD_LEGACY_SUPPORT=0 -DDEBUGLEVEL=0 -DZSTD_STRIP_ERROR_STRINGS=1 	    -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -c -o $@ $<

gen/emu/%.o: src/third_party/monocypher/%.c $(wildcard src/third_party/monocypher/*.h) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -w -Isrc/third_party/monocypher -ffunction-sections -fdata-sections -c -o $@ $<

gen/emu/%.o: src/third_party/miniz/%.c $(wildcard src/third_party/miniz/*.h) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -w $(MINIZ_DEFS) -Isrc/third_party/miniz -ffunction-sections -fdata-sections -c -o $@ $<

gen/lzma/%.o: src/third_party/lzma/%.c $(wildcard src/third_party/lzma/*.h) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -w -DZ7_PPMD_SUPPORT -ffunction-sections -fdata-sections -c -o $@ $<

gen/smb2/%.o: $(SMB2_DIR)/lib/%.c $(wildcard $(SMB2_DIR)/lib/*.h $(SMB2_DIR)/include/*.h $(SMB2_DIR)/include/smb2/*.h $(SMB2_DIR)/ps5/*.h) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -w -DHAVE_CONFIG_H '-D_U_=__attribute__((unused))' -D_FILE_OFFSET_BITS=64 -I$(SMB2_DIR)/ps5 -I$(SMB2_DIR)/include -I$(SMB2_DIR)/include/smb2 -I$(SMB2_DIR)/lib \
	    -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -c -o $@ $<

gen/lz4/%.o: src/third_party/lz4/%.c $(LZ4_HDRS) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -ffunction-sections -fdata-sections -c -o $@ $<

gen/ntfsb/%.o: src/third_party/ntfsb/%.c $(NTFSB_HDRS) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -c -o $@ $<

gen/bearssl/%.o: $(BSSL_DIR)/src/%.c Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -w -I$(BSSL_DIR)/inc -I$(BSSL_DIR)/src -ffunction-sections -fdata-sections -c -o $@ $<

# Packed in portions: one command line with all 277 objects is cut short on Windows (the last ones went missing).
$(BSSL_LIB): $(BSSL_OBJS)
	rm -f $@
	$(file >gen/bearssl.lst,$(BSSL_OBJS))
	tr ' ' '\n' < gen/bearssl.lst | grep . | xargs -n 30 "$(PS5_PAYLOAD_SDK)/bin/prospero-ar" qc $@
	"$(PS5_PAYLOAD_SDK)/bin/prospero-ar" s $@

gen/fast/%.o: src/%.c $(HDRS) Makefile gen/sdk.stamp | gen
	mkdir -p $(dir $@)
	$(CC) -O2 -Wall -Wextra -Werror -Isrc -Isrc/third_party \
	    -ffunction-sections -fdata-sections \
	    -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -c -o $@ $<

# Which SDK built the objects is not something file times can tell make: an SDK
# put in place later has files with older dates (a release's own), and make saw
# nothing to do. The stamp holds a checksum of the SDK's start-up code; its
# recipe runs every time (FORCE) and rewrites it only when that changed, so a
# change of SDK rebuilds everything that depends on it.
gen/sdk.stamp: FORCE | gen
	@sum=$$(cksum < '$(PS5_PAYLOAD_SDK)/target/lib/crt1.o' 2>/dev/null) || sum="unlesbar-$$(date +%s)"; \
	 new="crt1=$$sum"; \
	 [ "$$(cat $@ 2>/dev/null)" = "$$new" ] || printf '%s\n' "$$new" > $@

check-sdk-firmware:
	@$(PYTHON) tools/check_sdk_firmware.py sdk "$(PS5_PAYLOAD_SDK)" $(FW_NEED)

$(BIN): Makefile $(SRCS) $(HDRS) $(GEN_SRCS) $(CJSON_OBJ) $(SQLITE_OBJ) $(DEFLATE_OBJS) $(LZ4_OBJS) $(NTFSB_OBJS) $(ZSTD_OBJS) $(EMU_OBJS) $(LZMA_OBJS) $(SMB2_OBJS) $(FAST_OBJS) $(BSSL_LIB) \
        $(SHELLUI_STUB) gen/sdk.stamp | check-sdk-firmware
	$(CC) $(CFLAGS) -I$(BSSL_DIR)/inc -I$(SMB2_DIR)/include $(LDFLAGS) -o $@ $(SRCS) $(GEN_SRCS) $(CJSON_OBJ) $(SQLITE_OBJ) $(DEFLATE_OBJS) $(LZ4_OBJS) $(NTFSB_OBJS) $(ZSTD_OBJS) $(EMU_OBJS) $(LZMA_OBJS) $(SMB2_OBJS) $(FAST_OBJS) $(BSSL_LIB) $(LDADD)
	"$(PS5_PAYLOAD_SDK)/bin/prospero-strip" --strip-all $@
	@$(PYTHON) tools/check_sdk_firmware.py elf $@ $(FW_NEED) >/dev/null || { rm -f $@; exit 1; }

deploy: $(BIN)
	$(PS5_DEPLOY) -h $(PS5_HOST) -p $(PS5_PORT) $(BIN)

# Everything a person actually installs, collected in one place. The version is
# read from the header so the folder name cannot drift away from the build.
# "and", not "&", and deliberately so.
#
# The app calls itself "PS5 Cooling & System Center - Pro" everywhere a person reads
# it. This is a path, and paths get pasted into shells. On Windows "&" is a
# command separator in cmd.exe and the call operator in PowerShell, so an
# unquoted paste would break in a way that looks like a missing file. The
# recipe below quotes every use, but the person copying the path is not bound
# by the recipe.
RELEASE := PS5 Cooling and System Center v$(VERSION)
RELEASE_MAIN := PS5_Cooling_System_Center_v$(VERSION).elf

# Ausgeliefert werden nur noch die App, FAKE86921.zip (tools/make_starter.sh)
# und die LIESMICH. Installer-ELF und Kachel-Paket entfallen seit 19.10.2026:
# Die App legt die Kachel selbst als Ordner an (src/tile.c).

# Dieses Ziel löscht nichts, was es nicht selbst angelegt hat. Früher räumte
# `rm -rf` den Ordner der Version leer, auch wenn dort von Hand Dazugelegtes
# lag — und die Release-Ordner sind nicht in git, es wäre unwiederbringlich
# fort gewesen. Jetzt werden nur die Dateien dieses Laufs überschrieben; liegt
# sonst etwas im Ordner (auch ein Paket mit anderem Namen, das sonst
# mitausgeliefert würde), bricht das Ziel mit einer Liste ab. Thumbs.db und
# desktop.ini legt Windows von selbst an und stören nicht.
release: $(BIN)
	@[ -n "$(VERSION)" ] || { \
	  echo "release: PS5TM_VERSION ließ sich nicht lesen (PYTHON=$(PYTHON)) — der Ordnername wäre falsch." >&2; \
	  exit 1; }
	@if [ -d "$(RELEASE)" ]; then \
	  foreign=$$(ls -A "$(RELEASE)" | grep -v -x -F \
	    -e "$(RELEASE_MAIN)" -e LIESMICH.txt -e FAKE86921.zip -e FAKE86922.zip -e payload-manager.json \
	    -e Thumbs.db -e desktop.ini); \
	  if [ -n "$$foreign" ]; then \
	    echo "release: In \"$(RELEASE)\" liegt, was dieses Ziel nicht selbst anlegt — es löscht nichts:" >&2; \
	    printf '  %s\n' "$$foreign" >&2; \
	    echo "Verschieben oder löschen, dann erneut." >&2; \
	    exit 1; \
	  fi; \
	fi
	mkdir -p "$(RELEASE)"
	cp -f $(BIN) "$(RELEASE)/$(RELEASE_MAIN)"
	@if [ -f docs/LIESMICH.txt ]; then cp -f docs/LIESMICH.txt "$(RELEASE)/"; \
	 else echo "release: docs/LIESMICH.txt fehlt — der Ordner bekommt keine LIESMICH." >&2; fi
	@echo ""
	@ls -la "$(RELEASE)"

clean:
	rm -rf $(BIN) gen

FORCE:

.PHONY: all clean deploy release check-sdk-firmware FORCE
