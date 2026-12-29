# Come2Store for the PS4 (OpenOrbis). Output: IV0002-WRZT00001_00-WRZUTNIASKLEP000.pkg
#   export OO_PS4_TOOLCHAIN=/path/PS4Toolchain && make
TITLE       := Come2Store
VERSION     := 01.46
TITLE_ID    := WRZT00001
CONTENT_ID  := IV0002-WRZT00001_00-WRZUTNIASKLEP000
TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
INTDIR      := build-ps4
PKGTOOL     := DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/linux/PkgTool.Core
AUTHINFO    := 000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
LIBS        := -luser_mem_sys -lc++ -lz -lc -lkernel -lcurl -lpolarssl -lsqlite -lSceLibcInternal \
               -lSceSysmodule -lSceSystemService -lSceUserService -lSceNet -lSceSsl -lSceHttp \
               -lScePad -lorbisPad -lorbisGl -lScePigletv2VSH -lSceVideoOut \
               -lSceBgft -lSceAppInstUtil -lSceLncUtil -lSceCommonDialog -lSceMsgDialog
OBJS        := $(patsubst src/%.c,$(INTDIR)/%.o,$(filter-out src/platform_sdl.c,$(wildcard src/*.c)))
CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -c -O2 -g -fno-omit-frame-pointer \
               -Wall -Werror -Wno-unused-function -Wno-int-to-pointer-cast -D__ORBIS__ -D__PS4__ -D_DEFAULT_SOURCE -std=c11 \
               -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -Iinclude -isystem vendor
# LLD 15 (tested), not 18: LLD 18 splits the data into two segments, create-fself makes two identical ones of them and the PS4 does not start the app (CE-41839-5)
LD_OO       ?= ld.lld-15
CLANG       ?= clang
# Address of the computer to start with. The default means nothing: the app finds the computer on the network by itself. Another one: make SERVER=http://192.168.0.5:8787
SERVER      ?= http://127.0.0.1:8787
LDFLAGS     := -m elf_x86_64 -pie --script link.x --wrap=clock_gettime --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o

# The menu song is optional: put it in assets/music.mp3 and it goes into the package by itself
MUSIC       := $(wildcard assets/music.mp3)
$(CONTENT_ID).pkg: pkg.gp4 eboot.bin sce_sys/param.sfo sce_sys/icon0.png Media/jb.prx $(MUSIC)
	sed '$(if $(MUSIC),s|^ *<file targ_path="assets/cacert.pem".*|&<file targ_path="$(MUSIC)" orig_path="$(MUSIC)" />|)' $< > pkg-now.gp4
	$(PKGTOOL) pkg_build pkg-now.gp4 .
	rm -f pkg-now.gp4

eboot.bin: $(OBJS) link.x
	printf 'const char store_build_id[] = "%s";\n' "$$(date -u +%Y-%m-%d)" > $(INTDIR)/build_id.c
	$(CLANG) $(CFLAGS) -DDEFAULT_SERVER='"$(SERVER)"' -o $(INTDIR)/build_id.o $(INTDIR)/build_id.c
	$(LD_OO) $(OBJS) $(INTDIR)/build_id.o -o $(INTDIR)/store.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/store.elf -out=$(INTDIR)/store.oelf --eboot "eboot.bin" --paid 0x3800000000000011 --authinfo $(AUTHINFO)
	@test "$$(readelf -lW $(INTDIR)/store.oelf 2>/dev/null | grep -c "LOAD.*RW")" = 1 || { echo "ERROR: duplicated data segment, use LLD 15"; rm -f $@; exit 1; }
	@grep -q "STORE_VERSION \"$$(echo $(VERSION) | sed s/^0//)\"" include/update.h || { echo "ERROR: different versions in the Makefile and in include/update.h"; rm -f $@; exit 1; }

sce_sys/param.sfo: Makefile
	$(PKGTOOL) sfo_new $@
	$(PKGTOOL) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(PKGTOOL) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(PKGTOOL) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 32
	$(PKGTOOL) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gde'
	$(PKGTOOL) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(PKGTOOL) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(PKGTOOL) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(PKGTOOL) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

$(INTDIR)/%.o: src/%.c $(wildcard include/*.h)
	@mkdir -p $(INTDIR)
	$(CLANG) $(CFLAGS) -DDEFAULT_SERVER='"$(SERVER)"' -o $@ $<
$(INTDIR)/fonts_embed.o: $(wildcard assets/fonts/*.ttf) $(wildcard assets/img/*.png)

$(INTDIR)/update.o: include/rescue_bin.h include/listen_bin.h
include/%_bin.h: ../../server/%.bin
	python3 -c "b=open('$<','rb').read();print('/* Made by the Makefile from server/$*.bin. Do not change by hand. */\nstatic const unsigned char %s_BIN[%d] = {%s};' % ('$*'.upper(), len(b), ','.join(map(str,b))))" > $@

$(INTDIR)/solo.o: include/applist.h
include/applist.h: ../../server/start.json applist.py
	python3 applist.py $< > $@

clean:
	rm -rf $(INTDIR) eboot.bin *.pkg sce_sys/param.sfo include/rescue_bin.h include/listen_bin.h include/applist.h
.PHONY: clean
