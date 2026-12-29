/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for
 * Come2Store. */
/*
 * PS4 platform layer (OpenOrbis). Module loading, the jailbreak PRX, the BGFT install sequence and the
 * paths are carried over from the previous Store (basic_6/source/{main,common_init,installpkg}.c).
 */
#include <stdbool.h>
#include <stddef.h>
#include <orbis/AppInstUtil.h>
#include <orbis/_types/audio_out.h>
#include <orbis/_types/ime_dialog.h>
#include <orbis/UserService.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/libkernel.h>
#include <orbisGl.h>
#include <orbisPad.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "boot.h"
#include "gl.h"
#include "lang.h"
#include "log.h"
#include "MsgDialog.h"
#include "thread.h"
#include "plat.h"
#include "utf8.h"

#ifndef APP_TID /* Come2Watch is built from the same code */
#define APP_TID "WRZT00001"
#define APP_NAME "Come2Store"
#endif
#define APP_DIR "/user/app/" APP_TID
#define SPARE_DIR "/data/" APP_NAME
static char home[64] = APP_DIR, cover_dir[96] = APP_DIR "/storedata";

/* creates the folders and checks whether a file can really be saved there. 0 or errno */
static int make_home(const char* dir) {
    static const char* const SUB[] = {"", "/logs", "/storedata", "/downloads"};
    char p[200];
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s%s", dir, SUB[i]);
        if (!mkdir(p, 0777)) chmod(p, 0777);
    }
    snprintf(home, sizeof home, "%s", dir);
    snprintf(cover_dir, sizeof cover_dir, "%s/storedata", dir);
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s%s/.probe", dir, SUB[i]);
        FILE* f = fopen(p, "w");
        if (!f || fputs("ok", f) < 0 || fclose(f)) return errno ? errno : EIO;
        unlink(p);
    }
    return 0;
}

#define SYSMODULE_MESSAGE_DIALOG 0x00A4 /* libSceMsgDialog.sprx */

#define SYSMODULE_INTERNAL_SYSTEM_SERVICE 0x80000010
#define SYSMODULE_INTERNAL_USER_SERVICE 0x80000011
#define SYSMODULE_INTERNAL_PAD 0x80000024
#define SYSMODULE_INTERNAL_NETCTL 0x80000009
#define SYSMODULE_INTERNAL_NET 0x8000001C
#define SYSMODULE_INTERNAL_HTTP 0x8000000A
#define SYSMODULE_INTERNAL_SSL 0x8000000B
#define SYSMODULE_INTERNAL_COMMON_DIALOG 0x80000018
#define SYSMODULE_INTERNAL_SYSUTIL 0x80000026
#define SYSMODULE_INTERNAL_BGFT 0x8000002A
#define SYSMODULE_INTERNAL_APPINSTUTIL 0x80000014

/* ------------------------------------------------------------------ BGFT (private API, as in installpkg.h)
 */

enum { BGFT_TASK_OPTION_INVISIBLE = 0x2 };

struct bgft_download_param {
    int user_id;
    int entitlement_type;
    const char* id;
    const char* content_url;
    const char* content_ex_url;
    const char* content_name;
    const char* icon_path;
    const char* sku_id;
    int option;
    const char* playgo_scenario_id;
    const char* release_date;
    const char* package_type;
    const char* package_sub_type;
    unsigned long package_size;
};

struct bgft_download_param_ex {
    struct bgft_download_param param;
    unsigned int slot;
};

struct bgft_task_progress {
    unsigned int bits;
    int error_result;
    unsigned long length;
    unsigned long transferred;
    unsigned long length_total;
    unsigned long transferred_total;
    unsigned int num_index;
    unsigned int num_total;
    unsigned int rest_sec;
    unsigned int rest_sec_total;
    int preparing_percent;
    int local_copy_percent;
};

struct bgft_init_params {
    void* heap;
    size_t heap_size;
};

int sceBgftServiceInit(struct bgft_init_params* params);
int sceBgftServiceIntDownloadRegisterTaskByStorageEx(struct bgft_download_param_ex* params, int* task_id);
int sceBgftServiceDownloadStartTask(int task_id);
int sceBgftServiceDownloadGetProgress(int task_id, struct bgft_task_progress* progress);

/* LncUtil lives in the SystemService module; Itemzflow and FPKGi+ launch games the same way */
typedef struct {
    uint32_t size;
    uint32_t user_id;
    uint32_t app_opt;
    uint64_t crash_report;
    uint32_t check_flag; /* 2: do not check for system updates */
} lnc_param_t;

int sceLncUtilInitialize(void);
int sceLncUtilLaunchApp(const char* title_id, const char* argv[], lnc_param_t* param);
int sysctlbyname(const char* name, void* oldp, size_t* oldlenp, const void* newp, size_t newlen);

/* liborbisPad / liborbisGl reference these debug hooks; the old Store stubbed them the same way */
void debugNetPrintf(int level, char* format, ...) { (void)level, (void)format; }

unsigned char* orbisNfsGetFileContent(const char* filename) {
    (void)filename;
    return NULL;
}

/* ------------------------------------------------------------------ state */

static bool running = true;
static OrbisPadConfig* pad_conf;
static char temp_dir[300];
static char ua[64];
static int fw_version;
static pthread_mutex_t install_mu = PTHREAD_MUTEX_INITIALIZER;
static bool appinst_ready, bgft_ready;

static int (*jailbreak_me)(void);

static void log_lock(bool lock, void* ud) {
    if (lock)
        pthread_mutex_lock((pthread_mutex_t*)ud);
    else
        pthread_mutex_unlock((pthread_mutex_t*)ud);
}

static pthread_t main_thread;

/* The toolchain's <signal.h> carries musl/Linux values, but the PS4 kernel is FreeBSD: use its ABI directly.
 */
#define BSD_SA_ONSTACK 0x0001
#define BSD_SA_RESETHAND 0x0004
#define BSD_SA_SIGINFO 0x0040
#define BSD_SIGBUS 10

struct bsd_stack {
    void* ss_sp;
    size_t ss_size;
    int ss_flags;
};

/* FreeBSD amd64 ucontext_t: uc_mcontext starts at +16; in it rbp +72, mc_addr (fault address) +136, rip +160,
   rsp +184. siginfo_t si_addr is at +24. */
#define UC_REG(uc, off) (*(const uint64_t*)((const char*)(uc) + 16 + (off)))
#define ALT_STACK (64 * 1024)

/* Each thread gets its own signal stack, so a report is written even when the crash is a stack overflow. */
void plat_thread_setup(void) {
    struct bsd_stack ss = {malloc(ALT_STACK), ALT_STACK, 0};
    if (ss.ss_sp && sigaltstack((const stack_t*)&ss, NULL) != 0) free(ss.ss_sp);
}

static void put(int fd, const char* fmt, ...) {
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) write(fd, b, n < (int)sizeof b ? n : (int)sizeof b - 1);
}

/* Crash report for crash.txt: rip and a frame-pointer backtrace, plus &main so the addresses can be mapped
   back to build-ps4/store.elf (address - main_runtime + main_in_elf). No stdio or malloc: the heap may be
   broken. */
static void on_signal(int sig, void* si, void* ucv) {
    extern const char store_build_id[];
    extern int main(int, char**);
    int fd = open(APP_DIR "/logs/crash.txt", O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (fd >= 0) {
        uint64_t rip = ucv ? UC_REG(ucv, 160) : 0, rbp = ucv ? UC_REG(ucv, 72) : 0,
                 rsp = ucv ? UC_REG(ucv, 184) : 0;
        uint64_t addr = ucv ? UC_REG(ucv, 136) : 0;
        put(fd, "signal %d build %s thread %s\n", sig, store_build_id,
            pthread_equal(pthread_self(), main_thread) ? "main" : "worker");
        put(fd, "fault_addr %#lx si_addr %#lx main %p\n", (unsigned long)addr,
            (unsigned long)(si ? *(const uint64_t*)((const char*)si + 24) : 0), (void*)main);
        put(fd, "rip %#lx rsp %#lx rbp %#lx (FreeBSD offsets; unverified on PS4)\n", (unsigned long)rip,
            (unsigned long)rsp, (unsigned long)rbp);
        /* raw dumps to pin down the PS4's real context layout: look for code addresses near main and stack
           addresses near this thread's stack */
        put(fd, "this frame %p\nsiginfo:", (void*)&fd);
        for (int i = 0; si && i < 8; i++) put(fd, " %#lx", (unsigned long)((const uint64_t*)si)[i]);
        put(fd, "\nucontext:\n");
        for (int i = 0; ucv && i < 80; i++)
            put(fd, "%s+%03x %#018lx", i % 4 ? "  " : (i ? "\n" : ""), i * 8,
                (unsigned long)((const uint64_t*)ucv)[i]);
        put(fd, "\nbacktrace (from rbp above):\n");
        /* walk saved rbp/return-address pairs; stop on anything that does not look like a frame */
        const uint64_t* fp = (const uint64_t*)rbp;
        for (int i = 0; i < 24 && fp && ((uintptr_t)fp & 7) == 0 && (uint64_t)(uintptr_t)fp >= rsp; i++) {
            put(fd, "  %#lx\n", (unsigned long)fp[1]);
            const uint64_t* next = (const uint64_t*)fp[0];
            if (next <= fp || (uintptr_t)next - (uintptr_t)fp > 8 * 1024 * 1024) break;
            fp = next;
        }
        close(fd);
    }
    _exit(128 + sig);
}

void plat_exit(int code) {
    log_info("[ps4] exit %d", code);
    sceSystemServiceLoadExec("exit", NULL);
    for (;;) sceKernelUsleep(100000); /* LoadExec does not return on success */
}

/* System message box with an OK button; blocks until it is closed. */
static void show_message(const char* msg) {
    if (sceSysmoduleLoadModule(SYSMODULE_MESSAGE_DIALOG) < 0) return;
    sceCommonDialogInitialize();
    sceMsgDialogInitialize();
    OrbisMsgDialogParam param;
    OrbisMsgDialogParamInitialize(&param);
    param.mode = ORBIS_MSG_DIALOG_MODE_USER_MSG;
    OrbisMsgDialogUserMessageParam user;
    memset(&user, 0, sizeof user);
    user.msg = msg;
    user.buttonType = ORBIS_MSG_DIALOG_BUTTON_TYPE_OK;
    param.userMsgParam = &user;
    if (sceMsgDialogOpen(&param) < 0) return;
    while (sceMsgDialogUpdateStatus() != ORBIS_COMMON_DIALOG_STATUS_FINISHED) sceKernelUsleep(16000);
    sceMsgDialogTerminate();
}

void plat_fatal(const char* fmt, ...) {
    char msg[512], box[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, tr(fmt), ap);
    va_end(ap);
    log_fatal("[ps4] %s", msg);
    snprintf(box, sizeof box, tr("%s can't start:\n%s\n\nLog: %s"), APP_NAME, msg, APP_DIR "/logs/store.log");
    show_message(box);
    plat_exit(1);
}

bool plat_init(int argc, char** argv) {
    (void)argc, (void)argv;
#ifdef PLAT_EARLY
    PLAT_EARLY();
#endif
    /* the jailbreak PRX ships in the pkg, same as before */
    int prx = sceKernelLoadStartModule("/app0/Media/jb.prx", 0, NULL, 0, 0, 0);
    if (prx < 0) plat_fatal("Could not load /app0/Media/jb.prx (0x%08X)", (unsigned)prx);
    int ret = sceKernelDlsym(prx, "jailbreak_me", (void**)&jailbreak_me);
    if (ret < 0 || !jailbreak_me) plat_fatal("jailbreak_me not found in jb.prx (0x%08X)", (unsigned)ret);
    if ((ret = jailbreak_me()) != 0) plat_fatal("Jailbreak failed (%d)", ret);

    /* The app's own folder; when the PS4 does not allow writing in it, a spare one in /data */
    int why = make_home(APP_DIR);
    if (why) make_home(SPARE_DIR);
    char was[200], now_log[200];
    snprintf(now_log, sizeof now_log, "%s/logs/store.log", home);
    snprintf(was, sizeof was, "%s/logs/store.prev.log", home);
    rename(now_log, was); /* after a hang it shows where things stopped */
    static pthread_mutex_t log_mu = PTHREAD_MUTEX_INITIALIZER;
    log_set_lock(log_lock, &log_mu);
    log_set_level(LOG_DEBUG);
    FILE* fp = fopen(now_log, "w");
    if (fp) log_add_fp(fp, LOG_DEBUG);
    extern const char store_build_id[]; /* generated at link time by the Makefile */
    log_info("[ps4] " APP_NAME " build %s", store_build_id);
    if (why) log_warn("[ps4] w " APP_DIR " cannot be written (%s), the data is in %s", strerror(why), home);

    static const uint32_t mods[] = {SYSMODULE_INTERNAL_SYSTEM_SERVICE,
                                    SYSMODULE_INTERNAL_USER_SERVICE,
                                    SYSMODULE_INTERNAL_PAD,
                                    SYSMODULE_INTERNAL_NETCTL,
                                    SYSMODULE_INTERNAL_NET,
                                    SYSMODULE_INTERNAL_HTTP,
                                    SYSMODULE_INTERNAL_SSL,
                                    SYSMODULE_INTERNAL_COMMON_DIALOG,
                                    SYSMODULE_INTERNAL_SYSUTIL,
                                    SYSMODULE_INTERNAL_BGFT,
                                    SYSMODULE_INTERNAL_APPINSTUTIL};
    for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++)
        if ((ret = sceSysmoduleLoadModuleInternal(mods[i])) != 0)
            plat_fatal("System module 0x%x failed to load (0x%08X)", mods[i], (unsigned)ret);
    log_info("[ps4] system modules loaded");

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    main_thread = pthread_self();
    /* this libc's sa_sigaction macro names the wrong member */
    sa.__sa_handler.__sa_sigaction = (void (*)(int, struct __siginfo*, void*))on_signal;
    /* FreeBSD flag values; a fault inside the handler ends the process */
    sa.sa_flags = BSD_SA_SIGINFO | BSD_SA_RESETHAND | BSD_SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    plat_thread_setup();
    int sigs[] = {SIGSEGV, BSD_SIGBUS, SIGILL, SIGFPE, SIGABRT};
    for (size_t i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, NULL);

    if (!orbisPadInit()) plat_fatal("Controller init failed");
    pad_conf = orbisPadGetConf();
    log_info("[ps4] pad ready");

    if ((ret = sceKernelLoadStartModule("/system/common/lib/libScePigletv2VSH.sprx", 0, NULL, 0, NULL,
                                        NULL)) < 0)
        plat_fatal("Piglet (libScePigletv2VSH) failed to load (0x%08X)", (unsigned)ret);
    sceSystemServiceHideSplashScreen();
    if ((ret = orbisGlInit(VW, VH)) <= 0) plat_fatal("OpenGL ES init failed (%d)", ret);
    /* liborbisGl leaves vsync off, so swaps return at once (the UI ran at 1000+ fps); plat_swap limits the
       rate instead. eglSwapInterval(1) is not an option: with it the first swaps never returned. */
    log_info("[ps4] GL ready");

    uint32_t sdk = 0;
    size_t len = sizeof sdk;
    sysctlbyname("kern.sdk_version", &sdk, &len, NULL, 0);
    snprintf(ua, sizeof ua, "StoreHAX/GL-0x%x", sdk);
    /* 0x09608001 -> 960 */
    int mj = (int)((sdk >> 28 & 15) * 10 + (sdk >> 24 & 15)),
        mn = (int)((sdk >> 20 & 15) * 10 + (sdk >> 16 & 15));
    if (mj >= 1 && mj < 30) fw_version = mj * 100 + mn;
    log_info("[ps4] firmware %d", fw_version);
    return true;
}

/* ------------------------------------------------------------------ audio */

/* libSceAudioOut is loaded at runtime, not linked: a library the system cannot resolve at launch stops the
   whole Store from starting, while a failed load here only means no music */
static int32_t (*sceAudioOutInit)(void);
static int32_t (*sceAudioOutOpen)(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t);
static int32_t (*sceAudioOutOutput)(int32_t, const void*);
static int32_t (*sceAudioOutClose)(int32_t);

static int audio_handle = -1;
static volatile int audio_quit;
static pthread_t audio_thread;
static audio_fn audio_cb;
static void* audio_user;

#define AUDIO_GRAIN 256 /* frames per sceAudioOutOutput, ~5.3 ms at 48 kHz */

static void* audio_main(void* arg) {
    (void)arg;
    static int16_t buf[2][AUDIO_GRAIN * 2];
    int b = 0;
    /* sceAudioOutOutput blocks until the previous grain has played, which paces this loop */
    while (!audio_quit) {
        audio_cb(buf[b], AUDIO_GRAIN, audio_user);
        sceAudioOutOutput(audio_handle, buf[b]);
        b ^= 1;
    }
    sceAudioOutOutput(audio_handle, NULL); /* wait for the last grain */
    return NULL;
}

static bool audio_lib_load(void) {
    int mod = sceKernelLoadStartModule("libSceAudioOut.sprx", 0, NULL, 0, NULL, NULL);
    if (mod < 0)
        mod = sceKernelLoadStartModule("/system/common/lib/libSceAudioOut.sprx", 0, NULL, 0, NULL, NULL);
    if (mod < 0) {
        log_warn("[ps4] no audio: libSceAudioOut did not load (0x%08X)", (unsigned)mod);
        return false;
    }
    if (sceKernelDlsym(mod, "sceAudioOutInit", (void**)&sceAudioOutInit) < 0 ||
        sceKernelDlsym(mod, "sceAudioOutOpen", (void**)&sceAudioOutOpen) < 0 ||
        sceKernelDlsym(mod, "sceAudioOutOutput", (void**)&sceAudioOutOutput) < 0 ||
        sceKernelDlsym(mod, "sceAudioOutClose", (void**)&sceAudioOutClose) < 0 || !sceAudioOutInit ||
        !sceAudioOutOpen || !sceAudioOutOutput || !sceAudioOutClose) {
        log_warn("[ps4] no audio: libSceAudioOut is missing functions");
        return false;
    }
    return true;
}

bool plat_audio_start(audio_fn fn, void* user) {
    log_info("[ps4] starting audio");
    if (!audio_lib_load()) return false;
    int ret = sceAudioOutInit();
    if (ret < 0) log_info("[ps4] sceAudioOutInit 0x%08X (already initialised is fine)", (unsigned)ret);
    int user_id = -1;
    sceUserServiceGetInitialUser(&user_id);
    audio_handle = sceAudioOutOpen(user_id, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, AUDIO_GRAIN, 48000,
                                   ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (audio_handle < 0) /* the system user, as some homebrew does */
        audio_handle = sceAudioOutOpen(0xFF, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, AUDIO_GRAIN, 48000,
                                       ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (audio_handle < 0) {
        log_warn("[ps4] no audio: sceAudioOutOpen 0x%08X (user %d)", (unsigned)audio_handle, user_id);
        return false;
    }
    audio_cb = fn;
    audio_user = user;
    audio_quit = 0;
    if (thread_start(&audio_thread, audio_main, NULL) != 0) {
        sceAudioOutClose(audio_handle);
        audio_handle = -1;
        return false;
    }
    log_info("[ps4] audio ready (port %d)", audio_handle);
    return true;
}

void plat_audio_stop(void) {
    if (audio_handle < 0) return;
    audio_quit = 1;
    pthread_join(audio_thread, NULL);
    sceAudioOutClose(audio_handle);
    audio_handle = -1;
}

void plat_shutdown(void) {
    plat_audio_stop();
    orbisPadFinish();
    orbisGlFinish();
}

bool plat_running(void) { return running; }

void plat_poll(pad_state_t* p) {
    memset(p, 0, sizeof *p);
    if (orbisPadUpdate() != 0 || !pad_conf || !pad_conf->padDataCurrent) return;
    unsigned int b = pad_conf->padDataCurrent->buttons;

    static const struct {
        unsigned int o;
        uint32_t m;
    } map[] = {{ORBISPAD_UP, BTN_UP},
               {ORBISPAD_DOWN, BTN_DOWN},
               {ORBISPAD_LEFT, BTN_LEFT},
               {ORBISPAD_RIGHT, BTN_RIGHT},
               {ORBISPAD_CROSS, BTN_CROSS},
               {ORBISPAD_CIRCLE, BTN_CIRCLE},
               {ORBISPAD_TRIANGLE, BTN_TRIANGLE},
               {ORBISPAD_SQUARE, BTN_SQUARE},
               {ORBISPAD_L1, BTN_L1},
               {ORBISPAD_R1, BTN_R1},
               {ORBISPAD_L2, BTN_L2},
               {ORBISPAD_R2, BTN_R2},
               {ORBISPAD_OPTIONS, BTN_OPTIONS},
               {ORBISPAD_TOUCH_PAD, BTN_TOUCHPAD},
               {ORBISPAD_R3, BTN_R3}};

    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (b & map[i].o) p->held |= map[i].m;
    float lx = (pad_conf->padDataCurrent->leftStick.x - 128) / 127.f;
    float ly = (pad_conf->padDataCurrent->leftStick.y - 128) / 127.f;
    p->lx = lx > 0.15f || lx < -0.15f ? lx : 0;
    p->ly = ly > 0.15f || ly < -0.15f ? ly : 0;
}

/* Structure layout worked out by jw-notes (FPKGi+, GPLv3); the SDK declares these functions without arguments
 */
typedef struct {
    int32_t event_count;
    bool ui_overlaid, in_background, cpu_mode7, streaming, out_of_vr_area;
    uint8_t reserved[125];
} sys_status_t;

typedef struct {
    int32_t type;
    uint8_t data[8192 + 64];
} sys_event_t;

int32_t sys_status(sys_status_t* st) __asm__("sceSystemServiceGetStatus");
int32_t sys_event(sys_event_t* ev) __asm__("sceSystemServiceReceiveEvent");

bool plat_away(void) {
    static double next;
    static bool away;
    double now = plat_now();
    if (now < next) return away;
    next = now + 0.2;
    sys_status_t st;
    memset(&st, 0, sizeof st);
    if (sys_status(&st) < 0) return away = false;
    static sys_event_t ev;
    for (int i = 0; i < st.event_count && i < 16; i++)
        if (sys_event(&ev) < 0) break;
    bool a = st.ui_overlaid || st.in_background;
    if (a != away)
        log_info("[ps4] %s (system window %d, in background %d)",
                 a ? "the person left" : "the person came back", st.ui_overlaid, st.in_background);
    return away = a;
}

void plat_notify(const char* text) {
    text = tr(text);
    static OrbisNotificationRequest rq;
    memset(&rq, 0, sizeof rq);
    rq.type = NotificationRequest;
    rq.targetId = -1;
    rq.useIconImageUri = 1;
    snprintf(rq.message, sizeof rq.message, "%s", text);
    snprintf(rq.iconUri, sizeof rq.iconUri, "cxml://psnotification/tex_icon_system");
    int r = sceKernelSendNotificationRequest(0, &rq, sizeof rq, 0);
    log_info("[ps4] notification: %s (0x%08X)", text, (unsigned)r);
}

void plat_quit(void) { running = false; }

const char* plat_build_id(void) {
    extern const char store_build_id[];
    return store_build_id;
}

/* ------------------------------------------------------------------ system keyboard */

bool plat_polish(void) {
    int32_t v = -1;
    /* PARAM_ID_LANG, PARAM_LANG_POLISH */
    return sceSystemServiceParamGetInt(1, &v) == 0 && v == 16;
}

/* libSceNetCtl also loaded on the fly: if it were missing, the app must still start */
bool plat_my_ip(char* out, size_t n) {
    static int (*init)(void), (*info)(int, void*);
    char got[512] = "";
    if (!info) {
        int mod = sceKernelLoadStartModule("libSceNetCtl.sprx", 0, NULL, 0, NULL, NULL);
        if (mod < 0)
            mod = sceKernelLoadStartModule("/system/common/lib/libSceNetCtl.sprx", 0, NULL, 0, NULL, NULL);
        if (mod < 0 || sceKernelDlsym(mod, "sceNetCtlInit", (void**)&init) < 0 ||
            sceKernelDlsym(mod, "sceNetCtlGetInfo", (void**)&info) < 0 || !init || !info) {
            log_warn("[ps4] do not know my address: libSceNetCtl 0x%08X", (unsigned)mod);
            info = NULL;
            return false;
        }
        init();
    }
    int r = info(14, got); /* SCE_NET_CTL_INFO_IP_ADDRESS */
    log_info("[ps4] my address: %.15s (0x%08X)", got, (unsigned)r);
    snprintf(out, n, "%.15s", got);
    return r == 0 && strchr(out, '.');
}

/* libSceImeDialog is loaded at runtime for the same reason as the audio library */
static int (*ime_init)(const OrbisImeDialogSetting*, void*);
static OrbisDialogStatus (*ime_status)(void);
static int (*ime_result)(OrbisDialogResult*);
static void (*ime_term)(void);
static bool ime_active;
static uint16_t ime_title[64], ime_text[260]; /* the dialog works in UTF-16 */

static bool ime_load(void) {
    if (ime_init) return true;
    int r = sceSysmoduleLoadModule(0x0096); /* SCE_SYSMODULE_IME_DIALOG */
    if (r < 0) log_warn("[ps4] IME dialog sysmodule 0x%08X", (unsigned)r);
    int mod = sceKernelLoadStartModule("libSceImeDialog.sprx", 0, NULL, 0, NULL, NULL);
    if (mod < 0)
        mod = sceKernelLoadStartModule("/system/common/lib/libSceImeDialog.sprx", 0, NULL, 0, NULL, NULL);
    if (mod < 0) {
        log_warn("[ps4] no keyboard: libSceImeDialog did not load (0x%08X)", (unsigned)mod);
        return false;
    }
    if (sceKernelDlsym(mod, "sceImeDialogInit", (void**)&ime_init) < 0 ||
        sceKernelDlsym(mod, "sceImeDialogGetStatus", (void**)&ime_status) < 0 ||
        sceKernelDlsym(mod, "sceImeDialogGetResult", (void**)&ime_result) < 0 ||
        sceKernelDlsym(mod, "sceImeDialogTerm", (void**)&ime_term) < 0 || !ime_init || !ime_status ||
        !ime_result || !ime_term) {
        log_warn("[ps4] no keyboard: libSceImeDialog is missing functions");
        ime_init = NULL;
        return false;
    }
    return true;
}

static void to_utf16(const char* s, uint16_t* out, size_t n) {
    size_t i = 0;
    while (s && *s && i + 1 < n) {
        uint32_t c = utf8_next(&s);
        out[i++] = c < 0x10000 ? (uint16_t)c : '?';
    }
    out[i] = 0;
}

static void from_utf16(const uint16_t* s, char* out, int n) {
    int i = 0;
    for (; *s && i + 4 < n; s++) {
        unsigned c = *s;
        if (c < 0x80)
            out[i++] = (char)c;
        else if (c < 0x800) {
            out[i++] = (char)(0xC0 | c >> 6);
            out[i++] = (char)(0x80 | (c & 63));
        } else {
            out[i++] = (char)(0xE0 | c >> 12);
            out[i++] = (char)(0x80 | (c >> 6 & 63));
            out[i++] = (char)(0x80 | (c & 63));
        }
    }
    out[i] = 0;
}

bool plat_text_begin(const char* title, const char* initial) {
    if (ime_active || !ime_load()) return false;
    memset(ime_text, 0, sizeof ime_text);
    to_utf16(tr(title), ime_title, sizeof ime_title / 2);
    to_utf16(initial, ime_text, sizeof ime_text / 2);
    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof p);
    p.userId = 0xFE; /* everyone, as the original Store did */
    p.type = ORBIS_TYPE_TYPE_URL;
    p.enterLabel = ORBIS_BUTTON_LABEL_DEFAULT;
    p.maxTextLength = 255;
    p.inputTextBuffer = (wchar_t*)ime_text;
    p.title = (const wchar_t*)ime_title;
    int r = ime_init(&p, NULL);
    if (r < 0) {
        log_warn("[ps4] sceImeDialogInit 0x%08X", (unsigned)r);
        return false;
    }
    ime_active = true;
    return true;
}

int plat_text_poll(char* out, int n) {
    if (!ime_active) return -1;
    OrbisDialogStatus st = ime_status();
    if (st == ORBIS_DIALOG_STATUS_RUNNING) return 0;
    int ret = -1;
    if (st == ORBIS_DIALOG_STATUS_STOPPED) {
        OrbisDialogResult res;
        memset(&res, 0, sizeof res);
        ime_result(&res);
        if (res.endstatus == ORBIS_DIALOG_OK) {
            from_utf16(ime_text, out, n);
            ret = 1;
        }
    }
    ime_term();
    ime_active = false;
    return ret;
}

const char* plat_text_preview(void) { return NULL; }

void plat_begin_frame(int* w, int* h) {
    *w = VW;
    *h = VH;
    glClearColor(0x0d / 255.f, 0x0d / 255.f, 0x10 / 255.f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void plat_swap(void) {
    static int swaps;
    /* a stall in the first swaps shows up as the last line */
    if (swaps < 3) log_info("[ps4] swap %d", swaps);
    orbisGlSwapBuffers();
    if (swaps < 3) log_info("[ps4] swap %d done", swaps);
    swaps++;
    /* never more than 60 frames a second, even if the swap does not wait for vsync */
    static double next;
    double now = plat_now();
    if (next > now) {
        sceKernelUsleep((unsigned)((next - now) * 1e6));
        next += 1.0 / 60;
    } else
        next = now + 1.0 / 60;
}

/* Wall-clock seconds since the process started. Not clock_gettime(CLOCK_MONOTONIC): the toolchain's value (1,
   from musl) is CLOCK_VIRTUAL on the PS4's FreeBSD kernel, i.e. this process's CPU time, which made every
   animation crawl and the frame limiter stall. */
double plat_now(void) { return sceKernelGetProcessTime() * 1e-6; }

/* After jailbreak_me the process is out of its sandbox and /app0 no longer resolves; the pkg's files are
   reached through the pfsmnt mount instead (the old Store's asset_path did the same). */
const char* plat_asset_dir(void) {
    static const char* dir;
    if (!dir)
        dir = access("/mnt/sandbox/pfsmnt/" APP_TID "-app0/assets", R_OK) == 0
                  ? "/mnt/sandbox/pfsmnt/" APP_TID "-app0/assets"
                  : "/app0/assets";
    return dir;
}

/* straight to the kernel: 190 is lstat. The struct stat layout is the same as in the ordinary stat from
 * libkernel */
int plat_lstat(const char* path, struct stat* st) {
    long ret;
    uint8_t bad;

    union {
        struct stat st;
        unsigned char raw[512];
    } a;

    memset(&a, 0, sizeof a);
    register const char* a1 __asm__("rdi") = path;
    register void* a2 __asm__("rsi") = &a;
    __asm__ volatile("syscall; setc %1"
                     : "=a"(ret), "=qm"(bad), "+r"(a1), "+r"(a2)
                     : "0"(190L)
                     : "rcx", "rdx", "r8", "r9", "r10", "r11", "cc", "memory");
    if (!bad) {
        *st = a.st;
        return 0;
    }
    /* the kernel does not offer it: ordinary stat, only links then look like their targets */
    if (ret == 78 || ret == EPERM) {
        static bool told;
        if (!told) {
            told = true;
            log_warn("[ps4] lstat not available (%ld), using stat", ret);
        }
        return stat(path, st);
    }
    errno = (int)ret;
    return -1;
}

/* kernel structure (FreeBSD 9), because the tool headers describe the Linux one. Layout after FPKGi+
 * (src/core/fs.cpp) */
typedef union {
    struct {
        uint32_t version, type;
        uint64_t flags, bsize, iosize, blocks, bfree;
        int64_t bavail;
    } fs;

    unsigned char raw[1024];
} statfs_t;

static bool disk(const char* path, statfs_t* out) {
    statfs_t a;
    long ret;
    uint8_t bad;
    memset(&a, 0, sizeof a);
    register const char* a1 __asm__("rdi") = path;
    register void* a2 __asm__("rsi") = &a;
    __asm__ volatile("syscall; setc %1"
                     : "=a"(ret), "=qm"(bad), "+r"(a1), "+r"(a2)
                     : "0"(396L)
                     : "rcx", "rdx", "r8", "r9", "r10", "r11", "cc", "memory");
    /* anything that does not match: better "unknown" than a wrong number */
    if (bad || a.fs.version != 0x20030518u || !a.fs.bsize || a.fs.bsize > (64u << 20) || !a.fs.blocks ||
        a.fs.bfree > a.fs.blocks) {
        static bool told;
        if (!told) {
            told = true;
            log_warn("[ps4] free space unknown: %ld, version 0x%x", ret, a.fs.version);
        }
        return false;
    }
    *out = a;
    return true;
}

bool plat_space(const char* path, uint64_t* avail, uint64_t* total) {
    statfs_t a;
    if (!disk(path, &a)) return false;
    *avail = a.fs.bavail > 0 ? (uint64_t)a.fs.bavail * a.fs.bsize : 0;
    if (total) *total = a.fs.blocks * a.fs.bsize;
    return true;
}

bool plat_readonly(const char* path) {
    statfs_t a;
    return disk(path, &a) && (a.fs.flags & 1); /* MNT_RDONLY */
}

/* the folder always exists, but only a plugged-in USB drive is a separate disk */
bool plat_usb_dir(int i, char* out, size_t n) {
    struct stat top, st;
    snprintf(out, n, "/mnt/usb%d", i);
    return !stat("/mnt", &top) && !stat(out, &st) && S_ISDIR(st.st_mode) && st.st_dev != top.st_dev;
}

void plat_keep_awake(void) {
    static double next;
    double t = plat_now();
    if (t < next) return;
    next = t + 5;
    sceSystemServicePowerTick();
}

/* GoldHEN SDK, Copyright (c) 2022 GoldHEN, MIT: syscall 500, command 0 version, 2 system permissions, 3 back
 */
typedef struct {
    uint32_t uid, ruid, rgid, groups;
    uint64_t paid, caps[2];
    void *prison, *cdir, *jdir, *rdir;
} hen_backup_t;

static long hen(long cmd, void* data, bool* carry) {
    long ret;
    uint8_t err;
    register long a1 __asm__("rdi") = cmd;
    register void* a2 __asm__("rsi") = data;
    __asm__ volatile("syscall; setc %1"
                     : "=a"(ret), "=qm"(err), "+r"(a1), "+r"(a2)
                     : "0"(500L)
                     : "rcx", "rdx", "r8", "r9", "r10", "r11", "cc", "memory");
    *carry = err;
    return ret;
}

bool plat_as_root(void (*fn)(void*), void* arg) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    void (*old)(int) = signal(12, SIG_IGN); /* SIGSYS on BSD: a missing GoldHEN must not kill us */
    hen_backup_t b;
    memset(&b, 0, sizeof b);
    unsigned was = (unsigned)getuid();
    /* measured on 9.60: version 0x100 comes with the error flag set, and ENOSYS (78) means no GoldHEN */
    bool c0, c2 = true, c3;
    long ver = hen(0, NULL, &c0), rc = -1;
    if (ver >= 0x100 && ver < 0x10000) rc = hen(2, &b, &c2);
    bool in = rc == 0 && !c2;
    log_info("[ps4] GoldHEN SDK 0x%lx (%d), permissions %ld (%d), uid %u -> %u", ver, c0, rc, c2, was,
             (unsigned)getuid());
    if (in) {
        fn(arg);
        long back = hen(3, &b, &c3);
        log_info("[ps4] back to ordinary permissions: %ld (%d), uid %u", back, c3, (unsigned)getuid());
    }
    if (old != SIG_ERR) signal(12, old);
    pthread_mutex_unlock(&mu);
    return in;
}

bool plat_as_user(unsigned uid, void (*fn)(void*), void* arg) {
    long ret = 183, back = 183; /* seteuid */
    uint8_t e1, e2;
    register long a1 __asm__("rdi") = (long)uid;
    __asm__ volatile("syscall; setc %1"
                     : "+a"(ret), "=qm"(e1), "+r"(a1)
                     :
                     : "rcx", "rdx", "rsi", "r8", "r9", "r10", "r11", "cc", "memory");
    log_info("[ps4] as user %u: %ld (%d), now %u", uid, ret, e1, (unsigned)geteuid());
    if (e1) return false;
    fn(arg);
    a1 = 0;
    __asm__ volatile("syscall; setc %1"
                     : "+a"(back), "=qm"(e2), "+r"(a1)
                     :
                     : "rcx", "rdx", "rsi", "r8", "r9", "r10", "r11", "cc", "memory");
    log_info("[ps4] back again: %ld (%d), now %u", back, e2, (unsigned)geteuid());
    return true;
}

/* the same place has two paths; we take the one this process really sees */
const char* plat_apps_data_dir(void) {
    static const char* const DIRS[] = {"/data", "/user/data"};
    static const char* found;
    for (size_t i = 0; !found && i < 2; i++) {
        DIR* d = opendir(DIRS[i]);
        int err = errno, n = 0;
        while (d && readdir(d)) n++;
        if (d) closedir(d);
        log_info("[ps4] %s: %s, entries %d", DIRS[i], d ? "visible" : strerror(err), n);
        if (n > 2) found = DIRS[i];
    }
    return found ? found : DIRS[0];
}

const char* plat_data_dir(void) { return home; }

const char* plat_cover_dir(void) { return cover_dir; }

const char* plat_temp_dir(void) {
    if (!temp_dir[0] && settings.temp_path[0])
        snprintf(temp_dir, sizeof temp_dir, "%s", settings.temp_path);
    else if (!temp_dir[0])
        snprintf(temp_dir, sizeof temp_dir, "%s/downloads", home);
    return temp_dir;
}

const char* plat_user_agent(void) { return ua; }

int plat_firmware(void) { return fw_version; }

bool plat_is_ps5(void) { return false; /* this build is the PS4 app */ }

static bool appinst_init(void) {
    if (!appinst_ready) appinst_ready = sceAppInstUtilInitialize() == 0;
    return appinst_ready;
}

static bool bgft_init(void) {
    if (bgft_ready) return true;
    static struct bgft_init_params params;
    params.heap_size = 1024 * 1024;
    params.heap = calloc(1, params.heap_size);
    if (!params.heap) return false;
    bgft_ready = sceBgftServiceInit(&params) == 0;
    return bgft_ready;
}

int plat_launch(const char* tid) {
    int user = -1, ret = sceUserServiceGetInitialUser(&user);
    if (ret < 0) return ret;
    ret = sceLncUtilInitialize();
    /* 0x80940018: already initialised */
    if (ret < 0) log_info("[ps4] LncUtil init 0x%08X", (unsigned)ret);
    lnc_param_t p;
    memset(&p, 0, sizeof p);
    p.size = sizeof p;
    p.user_id = (uint32_t)user;
    p.check_flag = 2;
    ret = sceLncUtilLaunchApp(tid, NULL, &p);
    log_info("[ps4] start %s -> 0x%08X", tid, (unsigned)ret);
    if (ret >= 0 || ret == (int)0x80940010 || ret == (int)0x80940011 || ret == (int)0x8094000C) return 0;
    return ret;
}

bool plat_app_installed(const char* tid) {
    int exists = 0;
    pthread_mutex_lock(&install_mu);
    bool ok = appinst_init() && sceAppInstUtilAppExists(tid, &exists) == 0;
    pthread_mutex_unlock(&install_mu);
    return ok && exists;
}

int plat_uninstall(const char* tid) {
    pthread_mutex_lock(&install_mu);
    int ret = appinst_init() ? sceAppInstUtilAppUnInstall(tid) : -1;
    pthread_mutex_unlock(&install_mu);
    log_info("[ps4] removing %s -> 0x%08X", tid, (unsigned)ret);
    return ret;
}

int plat_install_pkg(const char* pkg, const char* tid_hint, const char* name, progress_fn cb, void* user) {
    char title_id[16] = {0}, label[128];
    int is_app = 0, task = -1, ret;
    (void)tid_hint;
    pthread_mutex_lock(&install_mu);
    if (!appinst_init() || !bgft_init()) {
        pthread_mutex_unlock(&install_mu);
        return -1;
    }
    ret = sceAppInstUtilGetTitleIdFromPkg(pkg, title_id, &is_app);
    if (ret) goto fail;
    snprintf(label, sizeof label, "%s", name && name[0] ? name : title_id);

    struct bgft_download_param_ex dp;
    memset(&dp, 0, sizeof dp);
    dp.param.entitlement_type = 5;
    dp.param.id = "";
    dp.param.content_url = pkg;
    dp.param.content_name = label;
    dp.param.icon_path = "/update/fakepic.png";
    dp.param.playgo_scenario_id = "0";
    dp.param.option = BGFT_TASK_OPTION_INVISIBLE;
    dp.slot = 0;
    ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&dp, &task);
    if (ret == (int)0x80990088 || ret == (int)0x80990015) {
        /* already installed: the previous Store replaced it the same way. If the app is not there yet, its
           previous installation is still running in the system: it must not be removed from under it */
        int exists = 0;
        if (sceAppInstUtilAppExists(title_id, &exists) == 0 && !exists) goto fail;
        if ((ret = sceAppInstUtilAppUnInstall(title_id)) != 0) goto fail;
        ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&dp, &task);
    }
    if (ret) goto fail;
    if ((ret = sceBgftServiceDownloadStartTask(task)) != 0) goto fail;
    pthread_mutex_unlock(&install_mu);

    for (;;) {
        struct bgft_task_progress pr;
        memset(&pr, 0, sizeof pr);
        ret = sceBgftServiceDownloadGetProgress(task, &pr);
        if (ret) break;
        if (pr.error_result) {
            ret = pr.error_result;
            break;
        }
        if (cb && pr.length) cb(user, pr.transferred, pr.length);
        if (pr.length && pr.transferred >= pr.length) break;
        usleep(100000);
    }
    unlink(pkg);
    return ret;
fail:
    pthread_mutex_unlock(&install_mu);
    log_error("[ps4] install %s failed: 0x%08X", pkg, (unsigned)ret);
    unlink(pkg);
    return ret ? ret : -1;
}

const char* plat_error_text(int code) {
    if (code == (int)0x80990088 || code == (int)0x80990015)
        return "The PS4 is already installing this. Wait a few minutes.";
    return NULL; /* the UI shows the raw code */
}

void plat_screenshot(const char* path) { (void)path; }
