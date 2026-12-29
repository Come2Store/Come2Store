# Come2Watch for the PS4 (OpenOrbis), code shared with ../store. Output: IV0002-KINO00001_00-KINOZKOMPUTERA00.pkg
#   first build-ffmpeg.sh (FFMPEG=folder with include and lib)
#   export OO_PS4_TOOLCHAIN=/path/PS4Toolchain && make
TITLE       := Come2Watch
VERSION     := 00.90
TITLE_ID    := KINO00001
CONTENT_ID  := IV0002-KINO00001_00-KINOZKOMPUTERA00
TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
INTDIR      := build-ps4
PKGTOOL     := DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/linux/PkgTool.Core
AUTHINFO    := 000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
FFMPEG      ?= $(abspath $(OO_PS4_TOOLCHAIN)/../ffmpeg)
LIBS        := -lavformat -lavcodec -lswscale -lswresample -lavutil -luser_mem_sys -lc++ -lz -lc -lkernel -lcurl -lpolarssl -lsqlite -lSceLibcInternal \
               -lSceSysmodule -lSceSystemService -lSceUserService -lSceNet -lSceSsl -lSceHttp \
               -lScePad -lorbisPad -lorbisGl -lScePigletv2VSH -lSceVideoOut \
               -lSceBgft -lSceAppInstUtil -lSceLncUtil -lSceCommonDialog -lSceMsgDialog
S           := ../store/src
SRCS        := $(wildcard src/*.c) $(addprefix $(S)/,gfx.c art.c fonts_embed.c ini.c lang.c log.c net.c control.c platform_ps4.c)
OBJS        := $(addprefix $(INTDIR)/,$(notdir $(SRCS:.c=.o)))
VPATH       := src $(S)
CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -c -O2 -g -fno-omit-frame-pointer \
               -Wall -Werror -Wno-unused-function -Wno-int-to-pointer-cast -D__ORBIS__ -D__PS4__ -D_DEFAULT_SOURCE -std=c11 \
               -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -Iinclude -I$(FFMPEG)/include -I../store/include -isystem ../store/vendor -include watch_defs.h -Wa,-I../store
# LLD 15 (tested), not 18: LLD 18 splits the data into two segments, create-fself makes two identical ones of them and the PS4 does not start the app (CE-41839-5)
LD_OO       ?= ld.lld-15
CLANG       ?= clang
# Address of the computer to start with. The default means nothing: the app finds the computer on the network by itself. Another one: make SERVER=http://192.168.0.5:8787
SERVER      ?= http://127.0.0.1:8787
LDFLAGS     := -m elf_x86_64 -pie --script ../store/link.x --wrap=clock_gettime --wrap=pthread_create --eh-frame-hdr -L$(FFMPEG)/lib -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o

$(CONTENT_ID).pkg: pkg.gp4 eboot.bin sce_sys/param.sfo sce_sys/icon0.png Media/jb.prx
	$(PKGTOOL) pkg_build $< .

eboot.bin: $(OBJS) ../store/link.x
	printf 'const char store_build_id[] = "%s";\n' "$$(date -u +%Y-%m-%d)" > $(INTDIR)/build_id.c
	$(CLANG) $(CFLAGS) -DDEFAULT_SERVER='"$(SERVER)"' -o $(INTDIR)/build_id.o $(INTDIR)/build_id.c
	$(LD_OO) $(OBJS) $(INTDIR)/build_id.o -o $(INTDIR)/store.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/store.elf -out=$(INTDIR)/store.oelf --eboot "eboot.bin" --paid 0x3800000000000011 --authinfo $(AUTHINFO)
	@test "$$(readelf -lW $(INTDIR)/store.oelf 2>/dev/null | grep -c "LOAD.*RW")" = 1 || { echo "ERROR: duplicated data segment, use LLD 15"; rm -f $@; exit 1; }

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

$(INTDIR)/%.o: %.c $(wildcard include/*.h ../store/include/*.h)
	@mkdir -p $(INTDIR)
	$(CLANG) $(CFLAGS) -DDEFAULT_SERVER='"$(SERVER)"' -o $@ $<
$(INTDIR)/fonts_embed.o: $(wildcard assets/fonts/*.ttf) $(wildcard assets/img/*.png)

clean:
	rm -rf $(INTDIR) eboot.bin *.pkg sce_sys/param.sfo
.PHONY: clean
