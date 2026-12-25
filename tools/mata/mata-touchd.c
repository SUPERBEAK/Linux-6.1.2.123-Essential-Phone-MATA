/*
 * mata-touchd: Mainline Linux userspace multitouch daemon for Essential Phone PH-1 (mata)
 *
 * Bridges the Qualcomm QTC800S semi-incell touchscreen running on the SLPI DSP
 * (via mainline /dev/fastrpc-sdsp + qualcomm/fastrpc libsdsprpc) to a standard
 * Linux Type-B multitouch /dev/uinput input device.
 *
 * Keeps a single persistent FastRPC session open across display sleep/wake cycles:
 * watches DRM DSI connector dpms (Off -> Stop, On -> Start / DeInit+Init+Start)
 * so FastRPC sessions are never leaked by SIGKILL restarts.
 */

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "remote.h"

#define MAX_SLOTS 20
#define TOUCH_MAX_X 1311
#define TOUCH_MAX_Y 2559

/* FastRPC_Touch_UTF_* method scalars (from libfastrpc_utf_stub.so) */
#define SC_UTF_OPENSYS          0x02000100u
#define SC_UTF_INIT             0x03010100u
#define SC_UTF_DEINIT           0x04010000u
#define SC_UTF_START            0x05010000u
#define SC_UTF_STOP             0x06010000u
#define SC_UTF_SETPARAMS        0x0b020100u
#define SC_UTF_GETTOUCHEVENT    0x0c010100u
#define SC_UTF_CLOSESYS         0x0d010000u
#define SC_UTF_DOWNLOADFIRMWARE 0x0f020000u

/* Layout of the 2420-byte (0x974) UTF touch event struct returned by FastRPC_Touch_UTF_GetTouchEvent */
struct utf_touch_point {
    int32_t id;          /* +0 */
    int32_t x;           /* +4 */
    int32_t y;           /* +8 */
    int32_t tool;        /* +12 */
    int32_t major;       /* +16 */
    int32_t minor;       /* +20 */
    int32_t orientation; /* +24 */
    int32_t active;      /* +28 */
    int32_t pressure;    /* +32 */
    int32_t reserved[21];/* +36..119 (total 120 bytes per touch point) */
} __attribute__((packed));

struct utf_touch_event {
    int32_t status;      /* +0 */
    int32_t frame_id;    /* +4 */
    int32_t event_type;  /* +8 */
    int32_t flags;       /* +12 */
    int32_t num_touches; /* +16 */
    struct utf_touch_point touches[MAX_SLOTS]; /* +20 .. +2419 */
    uint8_t log_meta[20]; /* +2420 .. +2439 (total 0x988 = 2440 bytes) */
} __attribute__((packed));

static volatile sig_atomic_t g_running = 1;

static pthread_mutex_t g_state_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_state_cond = PTHREAD_COND_INITIALIZER;
static bool g_display_on = true;
static remote_handle64 g_rpc_h = 0;
static uint32_t g_utf_h = 0;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

/* Stub required when linking libsdsprpc.a without libyaml */
int get_dsp_arch_from_yaml(int domain, char *arch, size_t len) {
    (void)domain;
    (void)arch;
    (void)len;
    return -1;
}

static uint8_t *load_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "mata-touchd: failed to open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0) {
        fclose(f);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    *out_len = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    return buf;
}

static int utf_simple_cmd(remote_handle64 h, uint32_t sc, uint32_t utf_h) {
    remote_arg pra[1];
    memset(pra, 0, sizeof(pra));
    pra[0].buf.pv = &utf_h;
    pra[0].buf.nLen = sizeof(utf_h);
    return remote_handle64_invoke(h, sc, pra);
}

static int utf_init_cmd(remote_handle64 h, uint32_t utf_h) {
    remote_arg pra[2];
    uint32_t init_out = 0;
    memset(pra, 0, sizeof(pra));
    pra[0].buf.pv = &utf_h;    pra[0].buf.nLen = sizeof(utf_h);
    pra[1].buf.pv = &init_out; pra[1].buf.nLen = sizeof(init_out);
    return remote_handle64_invoke(h, SC_UTF_INIT, pra);
}

static void emit(int fd, uint16_t type, uint16_t code, int32_t val) {
    struct input_event ie;
    memset(&ie, 0, sizeof(ie));
    ie.type = type;
    ie.code = code;
    ie.value = val;
    if (write(fd, &ie, sizeof(ie)) < 0) {
        /* ignore transient write errors */
    }
}

static void release_all_slots(int ufd, bool slot_active[MAX_SLOTS], bool *any_down) {
    bool changed = false;
    for (int s = 0; s < MAX_SLOTS; s++) {
        if (slot_active[s]) {
            emit(ufd, EV_ABS, ABS_MT_SLOT, s);
            emit(ufd, EV_ABS, ABS_MT_TRACKING_ID, -1);
            slot_active[s] = false;
            changed = true;
        }
    }
    if (*any_down) {
        emit(ufd, EV_KEY, BTN_TOUCH, 0);
        *any_down = false;
        changed = true;
    }
    if (changed)
        emit(ufd, EV_SYN, SYN_REPORT, 0);
}

static void setup_abs(int fd, uint16_t code, int32_t min, int32_t max) {
    struct uinput_abs_setup abs;
    memset(&abs, 0, sizeof(abs));
    abs.code = code;
    abs.absinfo.minimum = min;
    abs.absinfo.maximum = max;
    ioctl(fd, UI_SET_ABSBIT, code);
    ioctl(fd, UI_ABS_SETUP, &abs);
}

static int create_uinput_device(void) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "mata-touchd: open(/dev/uinput) failed: %s\n", strerror(errno));
        return -1;
    }

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    setup_abs(fd, ABS_MT_SLOT, 0, MAX_SLOTS - 1);
    setup_abs(fd, ABS_MT_TRACKING_ID, 0, 65535);
    setup_abs(fd, ABS_MT_POSITION_X, 0, TOUCH_MAX_X);
    setup_abs(fd, ABS_MT_POSITION_Y, 0, TOUCH_MAX_Y);
    setup_abs(fd, ABS_MT_PRESSURE, 0, 255);
    setup_abs(fd, ABS_MT_TOUCH_MAJOR, 0, 255);
    setup_abs(fd, ABS_MT_TOUCH_MINOR, 0, 255);
    setup_abs(fd, ABS_X, 0, TOUCH_MAX_X);
    setup_abs(fd, ABS_Y, 0, TOUCH_MAX_Y);

    struct uinput_setup usetup;
    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor = 0x2e17;  /* Essential */
    usetup.id.product = 0x8005; /* QTC800S */
    usetup.id.version = 1;
    snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "Essential PH-1 QTC800S Touchscreen");

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        fprintf(stderr, "mata-touchd: UI_DEV_CREATE failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static bool read_dpms_on(const char *path, bool fallback) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return fallback;
    char buf[32];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return fallback;
    buf[n] = '\0';
    return (strncmp(buf, "On", 2) == 0);
}

static bool find_dpms_path(char *out, size_t out_sz) {
    glob_t gl;
    memset(&gl, 0, sizeof(gl));
    if (glob("/sys/class/drm/card*-DSI-*/dpms", 0, NULL, &gl) == 0 && gl.gl_pathc > 0) {
        snprintf(out, out_sz, "%s", gl.gl_pathv[0]);
        globfree(&gl);
        return true;
    }
    globfree(&gl);
    return false;
}

static int64_t suspend_time_ns(void) {
    struct timespec bt = {0}, mt = {0};
    clock_gettime(CLOCK_BOOTTIME, &bt);
    clock_gettime(CLOCK_MONOTONIC, &mt);
    return ((int64_t)bt.tv_sec - (int64_t)mt.tv_sec) * 1000000000LL +
           ((int64_t)bt.tv_nsec - (int64_t)mt.tv_nsec);
}

static void resume_qtc800s(void) {
    /* Wait for NT35597 panel + QTC800S power rails to stabilize */
    usleep(300000);

    int ret = utf_simple_cmd(g_rpc_h, SC_UTF_START, g_utf_h);
    if (ret != 0) {
        fprintf(stderr, "mata-touchd: UTF_Start returned %d, trying DeInit+Init+Start\n", ret);
        utf_simple_cmd(g_rpc_h, SC_UTF_DEINIT, g_utf_h);
        usleep(50000);
        int iret = utf_init_cmd(g_rpc_h, g_utf_h);
        ret = utf_simple_cmd(g_rpc_h, SC_UTF_START, g_utf_h);
        printf("mata-touchd: DeInit+Init(%d)+Start(%d)\n", iret, ret);
    } else {
        printf("mata-touchd: UTF_Start succeeded\n");
    }
    fflush(stdout);

    pthread_mutex_lock(&g_state_mtx);
    g_display_on = true;
    pthread_cond_broadcast(&g_state_cond);
    pthread_mutex_unlock(&g_state_mtx);
}

static void *dpms_monitor_thread(void *arg) {
    (void)arg;
    char dpms_path[256] = {0};

    for (int i = 0; i < 120 && g_running; i++) {
        if (find_dpms_path(dpms_path, sizeof(dpms_path)))
            break;
        usleep(250000);
    }

    if (dpms_path[0]) {
        printf("mata-touchd: monitoring display power at %s\n", dpms_path);
        fflush(stdout);
    } else {
        fprintf(stderr, "mata-touchd: warning: no DSI dpms sysfs node found\n");
    }

    bool prev_on = dpms_path[0] ? read_dpms_on(dpms_path, true) : true;
    int64_t prev_susp_ns = suspend_time_ns();

    while (g_running) {
        usleep(250000);
        if (!g_running)
            break;

        int64_t cur_susp_ns = suspend_time_ns();
        bool resumed_from_suspend = (cur_susp_ns - prev_susp_ns) > 500000000LL;
        prev_susp_ns = cur_susp_ns;

        if (!dpms_path[0])
            continue;

        bool cur_on = read_dpms_on(dpms_path, prev_on);
        if (prev_on && !cur_on) {
            printf("mata-touchd: display Off -> stopping QTC800S\n");
            fflush(stdout);

            pthread_mutex_lock(&g_state_mtx);
            g_display_on = false;
            pthread_mutex_unlock(&g_state_mtx);

            int ret = utf_simple_cmd(g_rpc_h, SC_UTF_STOP, g_utf_h);
            printf("mata-touchd: UTF_Stop returned %d\n", ret);
            fflush(stdout);
        } else if (!prev_on && cur_on) {
            printf("mata-touchd: display On -> resuming QTC800S\n");
            fflush(stdout);
            resume_qtc800s();
        } else if (resumed_from_suspend && prev_on && cur_on) {
            printf("mata-touchd: system resume with display On -> re-syncing QTC800S\n");
            fflush(stdout);

            pthread_mutex_lock(&g_state_mtx);
            g_display_on = false;
            pthread_mutex_unlock(&g_state_mtx);

            utf_simple_cmd(g_rpc_h, SC_UTF_STOP, g_utf_h);
            resume_qtc800s();
        }
        prev_on = cur_on;
    }

    /* Unblock GetTouchEvent on shutdown so main thread exits cleanly */
    pthread_mutex_lock(&g_state_mtx);
    pthread_cond_broadcast(&g_state_cond);
    pthread_mutex_unlock(&g_state_mtx);
    utf_simple_cmd(g_rpc_h, SC_UTF_STOP, g_utf_h);
    return NULL;
}

int main(int argc, char **argv) {
    const char *cfg_path = (argc > 1) ? argv[1] : "/lib/firmware/qcom/msm8998/essential/mata/hbtpcfg_qtc800s.dat";
    const char *fw_path  = (argc > 2) ? argv[2] : "/lib/firmware/qcom/msm8998/essential/mata/qtc800s_dsp.bin";
    const char *uri = "file:///libFastRPC_UTF_Forward_skel.so?FastRPC_Touch_skel_handle_invoke&_modver=1.0&_dom=sdsp";

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    int ufd = create_uinput_device();
    if (ufd < 0)
        return 1;

    remote_handle64 userpd_h = 0, h = 0;
    remote_handle64_open("'\":;./\\attachuserpd&_dom=sdsp", &userpd_h);
    int ret = remote_handle64_open(uri, &h);
    if (ret != 0) {
        fprintf(stderr, "mata-touchd: remote_handle64_open failed: %d\n", ret);
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        return 1;
    }

    remote_arg pra[3];
    uint32_t open_out[2] = {0, 0};
    memset(pra, 0, sizeof(pra));
    pra[0].buf.pv = open_out;
    pra[0].buf.nLen = sizeof(open_out);
    if ((ret = remote_handle64_invoke(h, SC_UTF_OPENSYS, pra)) != 0) {
        fprintf(stderr, "mata-touchd: OpenSys failed: %d\n", ret);
        goto err_close;
    }
    uint32_t utf_h = open_out[1];

    size_t cfg_len = 0;
    uint8_t *cfg = load_file(cfg_path, &cfg_len);
    if (!cfg) goto err_sys;
    uint32_t hdr[2] = { utf_h, (uint32_t)cfg_len };
    uint32_t err_map = 0;
    memset(pra, 0, sizeof(pra));
    pra[0].buf.pv = hdr;       pra[0].buf.nLen = 8;
    pra[1].buf.pv = cfg;       pra[1].buf.nLen = cfg_len;
    pra[2].buf.pv = &err_map;  pra[2].buf.nLen = 4;
    ret = remote_handle64_invoke(h, SC_UTF_SETPARAMS, pra);
    free(cfg);
    if (ret != 0) {
        fprintf(stderr, "mata-touchd: SetParams failed: %d (err_map=0x%x)\n", ret, err_map);
        goto err_sys;
    }

    size_t fw_len = 0;
    uint8_t *fw = load_file(fw_path, &fw_len);
    if (fw) {
        uint32_t fhdr[2] = { utf_h, (uint32_t)fw_len };
        memset(pra, 0, sizeof(pra));
        pra[0].buf.pv = fhdr; pra[0].buf.nLen = 8;
        pra[1].buf.pv = fw;   pra[1].buf.nLen = fw_len;
        remote_handle64_invoke(h, SC_UTF_DOWNLOADFIRMWARE, pra);
        free(fw);
    }

    if ((ret = utf_init_cmd(h, utf_h)) != 0) {
        fprintf(stderr, "mata-touchd: Init failed: %d\n", ret);
        goto err_sys;
    }

    if ((ret = utf_simple_cmd(h, SC_UTF_START, utf_h)) != 0) {
        fprintf(stderr, "mata-touchd: Start failed: %d\n", ret);
        goto err_sys;
    }

    g_rpc_h = h;
    g_utf_h = utf_h;

    pthread_t mon_tid;
    bool mon_started = (pthread_create(&mon_tid, NULL, dpms_monitor_thread, NULL) == 0);

    printf("mata-touchd: QTC800S running -> /dev/uinput ready!\n");
    fflush(stdout);

    bool slot_active[MAX_SLOTS];
    memset(slot_active, 0, sizeof(slot_active));
    bool any_down = false;
    struct utf_touch_event ev;

    while (g_running) {
        pthread_mutex_lock(&g_state_mtx);
        while (!g_display_on && g_running) {
            pthread_mutex_unlock(&g_state_mtx);
            release_all_slots(ufd, slot_active, &any_down);
            pthread_mutex_lock(&g_state_mtx);
            if (!g_display_on && g_running)
                pthread_cond_wait(&g_state_cond, &g_state_mtx);
        }
        pthread_mutex_unlock(&g_state_mtx);
        if (!g_running)
            break;

        memset(&ev, 0, sizeof(ev));
        memset(pra, 0, sizeof(pra));
        pra[0].buf.pv = &utf_h; pra[0].buf.nLen = 4;
        pra[1].buf.pv = &ev;    pra[1].buf.nLen = sizeof(ev);
        ret = remote_handle64_invoke(h, SC_UTF_GETTOUCHEVENT, pra);
        if (ret != 0) {
            if (!g_running)
                break;
            pthread_mutex_lock(&g_state_mtx);
            bool on = g_display_on;
            pthread_mutex_unlock(&g_state_mtx);
            if (!on) {
                /* Expected when UTF_Stop unblocks GetTouchEvent on display Off */
                release_all_slots(ufd, slot_active, &any_down);
                continue;
            }
            fprintf(stderr, "mata-touchd: GetTouchEvent error %d (retrying)\n", ret);
            usleep(100000);
            continue;
        }

        bool cur_active[MAX_SLOTS];
        memset(cur_active, 0, sizeof(cur_active));
        int n = ev.num_touches;
        if (n < 0) n = 0;
        if (n > MAX_SLOTS) n = MAX_SLOTS;

        int first_x = -1, first_y = -1;
        for (int i = 0; i < n; i++) {
            const struct utf_touch_point *tp = &ev.touches[i];
            if (!tp->active) continue;
            int slot = tp->id;
            if (slot < 0 || slot >= MAX_SLOTS) slot = i;
            cur_active[slot] = true;

            emit(ufd, EV_ABS, ABS_MT_SLOT, slot);
            if (!slot_active[slot]) {
                emit(ufd, EV_ABS, ABS_MT_TRACKING_ID, slot + 1);
                slot_active[slot] = true;
            }
            emit(ufd, EV_ABS, ABS_MT_POSITION_X, tp->x);
            emit(ufd, EV_ABS, ABS_MT_POSITION_Y, tp->y);
            if (tp->pressure > 0)
                emit(ufd, EV_ABS, ABS_MT_PRESSURE, tp->pressure);
            if (tp->major > 0)
                emit(ufd, EV_ABS, ABS_MT_TOUCH_MAJOR, tp->major);
            if (tp->minor > 0)
                emit(ufd, EV_ABS, ABS_MT_TOUCH_MINOR, tp->minor);

            if (first_x < 0) {
                first_x = tp->x;
                first_y = tp->y;
            }
        }

        int active_count = 0;
        for (int s = 0; s < MAX_SLOTS; s++) {
            if (cur_active[s]) {
                active_count++;
            } else if (slot_active[s]) {
                emit(ufd, EV_ABS, ABS_MT_SLOT, s);
                emit(ufd, EV_ABS, ABS_MT_TRACKING_ID, -1);
                slot_active[s] = false;
            }
        }

        if (active_count > 0 && !any_down) {
            emit(ufd, EV_KEY, BTN_TOUCH, 1);
            any_down = true;
        } else if (active_count == 0 && any_down) {
            emit(ufd, EV_KEY, BTN_TOUCH, 0);
            any_down = false;
        }
        if (first_x >= 0) {
            emit(ufd, EV_ABS, ABS_X, first_x);
            emit(ufd, EV_ABS, ABS_Y, first_y);
        }
        emit(ufd, EV_SYN, SYN_REPORT, 0);
    }

    if (mon_started)
        pthread_join(mon_tid, NULL);

    utf_simple_cmd(h, SC_UTF_STOP, utf_h);
    utf_simple_cmd(h, SC_UTF_DEINIT, utf_h);
err_sys:
    utf_simple_cmd(h, SC_UTF_CLOSESYS, utf_h);
err_close:
    remote_handle64_close(h);
    ioctl(ufd, UI_DEV_DESTROY);
    close(ufd);
    return 0;
}
