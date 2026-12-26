// =================== acknowledgements ==================
//   kaihen team for the plugin framework
//   switch2brew for the switch2 tools (and no, not the ones from devkitpro)
//   devkitpro team for the devkitpro tools (obviamente wtf)
//   ppkantorski for his amazing inspitation from vi2_surface.cpp
//   my switch2 for no bricking in the process :sob: :sob: 
//   

#ifdef DEBUG
#include <stdarg.h>
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <switch2/services/vi2.h>
#include <kaihen/plugin.h>

#pragma region vars

// ====================================00
//      HERE IS THE BUTTON COMBINATION 
const u64 COMBO = HidNpadButton_L | HidNpadButton_R | HidNpadButton_Down;

u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;

#define CLIENT_ID 0x4E58324EULL
#define PROC_KEY  0x4E58324E00000001ULL
#define LAYER_ID  0x4E58324E00000001ULL
#define IMG_W     64
#define IMG_H     36
#define IMG_PITCH 256
#define IMG_SIZE  0x3000

#define TITLE_HOME_SYS 0x0400000000000072ULL
#define TITLE_QLAUNCH  0x0400000000001000ULL
#define VI2_SEL_OVERLAY 7
#define VI2_SEL_MANAGER 0x8001

// ================
//  tint here!!!!1!
#define COLOR     RGBA8(120, 72, 0, 64)
// the alpha controlls the intensity of the filter.
// be aware: alpha on 0 will disable the tint and 128 or higher will put a giant orange square on your screen.
// 64 is a nice value atleast for me. the other rgb values im not so sure about

#define TICK_NS    20000000ULL
#define WAIT_TICKS 150  // 3s
#define DOCK_WAIT_NS 6000000000ULL // 6s. still in debug

// vi2:v graphics root
enum {
    Vi2Gpu_CreateClient   = 101,
    Vi2Gpu_DestroyClient  = 102,
    Vi2Gpu_RegisterBuffer = 241,
    Vi2Gpu_BindProcess    = 321,
    Vi2Gpu_UnbindProcess  = 322,
    Vi2Gpu_MapMemory      = 323,
    Vi2Gpu_UnmapMemory    = 324,
};

// nn::vi2::IVi2Session
enum {
    Vi2Sess_GetNotificationLimit = 1,
    Vi2Sess_GetSessionLimit      = 3,
    Vi2Sess_GetNotificationEvent = 11,
    Vi2Sess_OpenDisplay          = 101,
    Vi2Sess_CloseDisplay         = 102,
    Vi2Sess_OpenEndpoint         = 111,
    Vi2Sess_CloseEndpoint        = 112,
    Vi2Sess_RegisterClientState  = 201,
    Vi2Sess_UnregisterClient     = 202,
    Vi2Sess_PresentClientBuffer  = 229,
    Vi2Sess_BindClientDisplay    = 251,
    Vi2Sess_UnbindClientDisplay  = 252,
};

// vi2:m2 overlay routing
enum {
    Vi2Mgr_RouteScreen = 521,
    Vi2Mgr_SetOverlay  = 526,
    Vi2Mgr_OverlayOff  = 1,
    Vi2Mgr_OverlayOn   = 2,
    Vi2Mgr_RoutePid    = 1,
};

// 128-byte scanout descriptor sent with RegisterBuffer.
typedef struct {
    u32 format;
    u16 width_minus_one;
    u16 height_minus_one;
    u32 plane_offset;
    u32 plane_bytes;
    u64 plane_pitch;
    u32 attr0;
    u32 attr1;
    u64 row_stride;
    u8 reserved[128 - 40];
} OverlayImageDesc;
_Static_assert(sizeof(OverlayImageDesc) == 128, "overlay image desc");

typedef struct {
    u32 client;
    u32 image_id;
    OverlayImageDesc image;
    u32 flags;
    u32 count;
    u64 map_begin;
    u64 map_end;
    u32 nvmap;
    u64 reserved;
} NX_PACKED Vi2BufferRegister;
_Static_assert(sizeof(Vi2BufferRegister) == 172, "RegisterBuffer = 172 bytes");

typedef struct {
    u64 client;
    u8 slot;
    u8 pad[3];
    u32 image_id;
    Vi2PresentOptions options;
    Vi2Dependency producer;
} NX_PACKED Vi2PresentBuffer;
_Static_assert(sizeof(Vi2PresentBuffer) == 96, "PresentClientBuffer = 96 bytes");

typedef struct {
    u64 available;
    Vi2Dependency release;
} Vi2PresentReply;
_Static_assert(sizeof(Vi2PresentReply) == 24, "PresentClientBuffer reply = 24 bytes");

typedef struct {
    TipcService root;
    TipcService gpu;
    TipcService sess;
    Handle event;
    u32 *pixels;
    u32 client;
    u32 nvmap;
    u64 display;
    u64 endpoint;
    u64 layer;
    bool have_root;
    bool have_gpu;
    bool have_sess;
    bool bound;
    bool mapped;
    bool have_event;
    bool display_open;
    bool client_ready;
    bool display_bound;
    bool endpoint_open;
} Overlay;

#pragma endregion

#pragma region fnuctions

void __appInit(void) {}
void __appExit(void) {}

#ifdef DEBUG // make DEBUG=1
#define LOG_PATH "sdmc:/kaihen/plugins/nightx2/log.txt"

static void log_init(void)
{
    if (R_FAILED(fsInitialize()) || R_FAILED(fsdevMountSdmc()))
        return;
    FILE *f = fopen(LOG_PATH, "w");
    if (f)
        fclose(f);
}

// open and close logfile every time it writes lines 
// so we dont lose the log when the system crashes
//  (believe me, it will happen at some point)

__attribute__((format(printf, 1, 2)))
static void log_line(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, fmt);
    fprintf(f, "[%lu ms] ", armTicksToNs(armGetSystemTick()) / 1000000);
    vfprintf(f, fmt, args);
    va_end(args);
    fclose(f);
}
#define LOG(...) log_line(__VA_ARGS__)
#else // ONLY FOR DEBUG BUILDS, release doesnt log
#define log_init() ((void)0)
#define LOG(...)   ((void)0)
#endif

static inline bool step(const char *name, Result rc)
{
    (void)name; // no use in release
    LOG("%s %s 0x%x\n", name, R_SUCCEEDED(rc) ? "ok" : "fail", rc);
    return R_SUCCEEDED(rc);
}

static u64 packed_name(const char *name)
{
    return smServiceNameToU64(smEncodeName(name));
}

static Result open_vi2_child(const char *service, u32 selector, TipcService *root, TipcService *child)
{
    Handle h = INVALID_HANDLE;
    Result rc = smGetServiceOriginal(&h, smEncodeName(service));
    if (R_FAILED(rc))
        return rc;
    tipcCreate(root, h);
    return tipcDispatchIn(root, 1, selector, .out_num_objects = 1, .out_objects = child);
}

static bool combo_pressed(PadState *pad)
{
    padUpdate(pad);
    return (padGetButtons(pad) & COMBO) == COMBO && (padGetButtonsDown(pad) & COMBO);
}

static bool app_in_front(u64 pid) // false = juego abierto pero no esta delante
{
    static s32 seen = -1;
    static u64 seen_pid = 0;
    static bool front = true;
    PdmPlayEvent ev[16];
    s32 total = 0, first = 0, last = 0, n = 0;
    u64 tid = 0;

    if (R_FAILED(pdmqryGetAvailablePlayEventRange(&total, &first, &last)) || total <= 0)
        return front;
    if (last == seen && pid == seen_pid)
        return front;
    if (R_FAILED(pmdmntGetProgramId(&tid, pid)))
        return front;
    if (pid != seen_pid)
        front = true;
    if (R_FAILED(pdmqryQueryPlayEvent(last - 15 < first ? first : last - 15, ev, 16, &n)))
        return front;
    seen = last;
    seen_pid = pid;

    for (s32 i = n - 1; i >= 0; i--) {
        const u64 id = ((u64)ev[i].event_data.applet.program_id[0] << 32) | ev[i].event_data.applet.program_id[1];
        if (ev[i].play_event_type != PdmPlayEventType_Applet ||
            ev[i].event_data.applet.applet_id != AppletId_application ||
            (id != tid && id != (tid & ~0xFFFULL)))
            continue;
        const u8 type = ev[i].event_data.applet.event_type;
        front = type == PdmAppletEventType_Launch || type == PdmAppletEventType_InFocus;
        break;
    }
    return front;
}

static u64 pid_for_title(u64 title)
{
    u64 pid = 0;
    return R_SUCCEEDED(pmdmntGetProcessId(&pid, title)) ? pid : 0;
}

static u64 application_pid(void)
{
    u64 pid = 0;
    return R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) ? pid : 0;
}

static u64 menu_pid(void)
{
    const u64 home = pid_for_title(TITLE_HOME_SYS);
    return home ? home : pid_for_title(TITLE_QLAUNCH);
}

static int dock_mode(void)
{
    Service apm;
    u32 mode = 0;
    if (R_FAILED(smGetService(&apm, "apm")))
        return -1;
    Result rc = serviceDispatchOut(&apm, 1, mode);
    serviceClose(&apm);
    return R_SUCCEEDED(rc) ? (int)mode : -1;
}

static Result route_screen(TipcService *mgr, const char *screen, u64 target)
{
    const struct {
        u64 screen;
        u64 kind;
        u64 target;
    } in = { packed_name(screen), Vi2Mgr_RoutePid, target };
    return tipcDispatchIn(mgr, Vi2Mgr_RouteScreen, in);
}

static bool follow_target(TipcService *mgr, u64 pid)
{
    LOG("pid %lu\n", pid);
    if (pid && !step("screen0", route_screen(mgr, "screen0", pid)))
        return false;
    const u32 overlay = pid ? Vi2Mgr_OverlayOn : Vi2Mgr_OverlayOff;
    return step(pid ? "enable" : "disable", tipcDispatchIn(mgr, Vi2Mgr_SetOverlay, overlay));
}

// debug aun. true si cambio el dock y hay que crear la capa otra vez.
static bool filter_loop(TipcService *mgr, PadState *pad)
{
    HidHomeButtonState home;
    HidSleepButtonState power;
    HidCaptureButtonState capture;
    const int dock = dock_mode();
    u64 app = application_pid(), shown = 0;
    int wait = 0, held = 0;
    bool remake = false;
    bool handheld = padIsHandheld(pad);
    u8 pads = pad->active_id_mask;

    LOG("dock %d\n", dock);
    //se masca la tragedia
    for (u32 i = 0; !combo_pressed(pad); i++) {
        const bool home_down = hidGetHomeButtonStates(&home, 1) == 1 && home.buttons;
        const bool capture_down = hidGetCaptureButtonStates(&capture, 1) == 1 && capture.buttons;
        held = home_down ? held + 1 : 0;

        if (held >= 25 || (hidGetSleepButtonStates(&power, 1) == 1 && power.buttons)) {
            LOG(held ? "home largo\n" : "power\n");
            break;
        }
        if (i % 25 == 24) {
            const int now = dock_mode();
            if (dock >= 0 && now >= 0 && now != dock) {
                LOG("cambio de dock\n");
                remake = true;
                break;
            }
        }

        const u64 now = i % 10 ? app : application_pid();
        // Si cambian los mandos puede ser el dock: el filtro se aparta antes de que cambie la pantalla.
        const bool pads_changed = padIsHandheld(pad) != handheld || pad->active_id_mask != pads;
        handheld = padIsHandheld(pad);
        pads = pad->active_id_mask;
        if (pads_changed)
            LOG("mandos: portatil %d mascara 0x%x\n", handheld, pads);
        if (home_down || capture_down || pads_changed || now != app)
            wait = WAIT_TICKS;
        app = now;

        u64 want = shown;
        if (wait) {
            wait--;
            want = 0;
        } else if (i % 25 == 0) {
            want = !app ? menu_pid() : app_in_front(app) ? app : 0;
        }
        if (want != shown) {
            shown = want;
            if (!follow_target(mgr, want))
                break;
        }
        svcSleepThread(TICK_NS);
    }
    if (shown)
        follow_target(mgr, 0);
    return remake;
}

static bool run_filter(PadState *pad)
{
    TipcService root = {0}, mgr = {0};
    bool remake = false;
    bool pdm_ok = false;

    if (!step("pm", pmdmntInitialize()))
        return false;
    if (!step("pdm", pdmqryInitialize()))
        goto done;
    pdm_ok = true;

    {
        const Result opened = open_vi2_child("vi2:m2", VI2_SEL_MANAGER, &root, &mgr);
        if (!step("m2", opened))
            goto done;
    }

    if (step("screen1", route_screen(&mgr, "screen1", CLIENT_ID)) &&
        step("screen2", route_screen(&mgr, "screen2", CLIENT_ID)))
        remake = filter_loop(&mgr, pad);

done:
    if (mgr.session)
        tipcClose(&mgr);
    if (root.session)
        tipcClose(&root);
    if (pdm_ok)
        pdmqryExit();
    pmdmntExit();
    return remake;
}

static void fill_tint(u32 *pixels)
{
    // premultiplied alpha for vi2
    const u32 a = (u32)(COLOR) >> 24;
    const u32 px = RGBA8(((COLOR) & 0xff) * a / 255,
                         (((COLOR) >> 8) & 0xff) * a / 255,
                         (((COLOR) >> 16) & 0xff) * a / 255,
                         a);
    for (u32 i = 0; i < IMG_SIZE / 4; i++)
        pixels[i] = px;
    armDCacheFlush(pixels, IMG_SIZE);
}

static void describe_tint(OverlayImageDesc *desc)
{
    memset(desc, 0, sizeof(*desc));
    desc->format = 0x402;
    desc->width_minus_one = IMG_W - 1;
    desc->height_minus_one = IMG_H - 1;
    desc->plane_bytes = IMG_SIZE;
    desc->attr0 = 0xE4030601;
    desc->row_stride = IMG_PITCH;
}

static void overlay_close(Overlay *ov)
{
    if (ov->endpoint_open) {
        const struct { u64 display, endpoint; } in = { ov->display, ov->endpoint };
        step("clear", tipcDispatchIn(&ov->sess, Vi2Sess_CloseEndpoint, in));
        ov->endpoint_open = false;
    }
    if (ov->display_bound) {
        step("detach", tipcDispatchIn(&ov->sess, Vi2Sess_UnbindClientDisplay, ov->layer));
        ov->display_bound = false;
    }
    if (ov->client_ready) {
        step("close layer", tipcDispatchIn(&ov->sess, Vi2Sess_UnregisterClient, ov->layer));
        ov->client_ready = false;
    }
    if (ov->display_open) {
        step("close display", tipcDispatchIn(&ov->sess, Vi2Sess_CloseDisplay, ov->display));
        ov->display_open = false;
    }
    if (ov->have_event) {
        svcCloseHandle(ov->event);
        ov->event = INVALID_HANDLE;
        ov->have_event = false;
    }
    if (ov->mapped) {
        const struct { u64 key; u32 id; } NX_PACKED unmap = { PROC_KEY, ov->nvmap };
        if (step("free nvmap", tipcDispatchIn(&ov->gpu, Vi2Gpu_UnmapMemory, unmap))) {
            free(ov->pixels);
            ov->pixels = NULL;
        }
        ov->mapped = false;
    } else if (ov->pixels) {
        free(ov->pixels);
        ov->pixels = NULL;
    }
    if (ov->have_sess) {
        step("destroy client", tipcDispatchIn(&ov->gpu, Vi2Gpu_DestroyClient, ov->client));
        tipcClose(&ov->sess);
        ov->have_sess = false;
    }
    if (ov->bound) {
        const u64 key = PROC_KEY;
        step("unbind", tipcDispatchIn(&ov->gpu, Vi2Gpu_UnbindProcess, key));
        ov->bound = false;
    }
    if (ov->have_gpu) {
        tipcClose(&ov->gpu);
        ov->have_gpu = false;
    }
    if (ov->have_root) {
        tipcClose(&ov->root);
        ov->have_root = false;
    }
    LOG("fin\n");
}

static bool overlay_open(Overlay *ov)
{
    u32 session_limit = 0, notify_limit = 0;

    memset(ov, 0, sizeof(*ov));
    ov->event = INVALID_HANDLE;
    ov->display = packed_name("overlay");
    ov->endpoint = packed_name("default");
    ov->layer = LAYER_ID;

    const Result opened = open_vi2_child("vi2:v", VI2_SEL_OVERLAY, &ov->root, &ov->gpu);
    ov->have_root = ov->root.session != 0;
    ov->have_gpu = ov->gpu.session != 0;
    if (!step("vi2:v", opened))
        return false;

    const u64 leftover = PROC_KEY;
    tipcDispatchIn(&ov->gpu, Vi2Gpu_UnbindProcess, leftover); // drop leftover bind after a kaihen reload

    const struct { u64 key; u32 mode; } NX_PACKED bind = { PROC_KEY, 0 };
    if (!step("bind", tipcDispatchIn(&ov->gpu, Vi2Gpu_BindProcess, bind,
            .in_num_handles = 1, .in_handles = { CUR_PROCESS_HANDLE })))
        return false;
    ov->bound = true;

    const struct { u64 id, flags; } client = { CLIENT_ID, 0 };
    if (!step("client", tipcDispatchInOut(&ov->gpu, Vi2Gpu_CreateClient, client, ov->client,
            .out_num_objects = 1, .out_objects = &ov->sess)))
        return false;
    ov->have_sess = ov->sess.session != 0;

    ov->pixels = aligned_alloc(0x1000, IMG_SIZE);
    if (!ov->pixels) {
        LOG("mem fail\n");
        return false;
    }
    fill_tint(ov->pixels);

    const struct { u64 key, addr, size; } map = { PROC_KEY, (u64)ov->pixels, IMG_SIZE };
    if (!step("nvmap", tipcDispatchInOut(&ov->gpu, Vi2Gpu_MapMemory, map, ov->nvmap)))
        return false;
    ov->mapped = true;

    OverlayImageDesc image;
    describe_tint(&image);
    Vi2BufferRegister reg;
    memset(&reg, 0, sizeof(reg));
    reg.client = ov->client;
    reg.image_id = 1;
    memcpy(&reg.image, &image, sizeof(image));
    reg.count = 1;
    reg.nvmap = ov->nvmap;
    reg.map_begin = (u64)ov->nvmap << 32;
    reg.map_end = reg.map_begin | (IMG_SIZE - 1);
    if (!step("image", tipcDispatchIn(&ov->gpu, Vi2Gpu_RegisterBuffer, reg)))
        return false;

    if (!step("slots", tipcDispatchOut(&ov->sess, Vi2Sess_GetSessionLimit, session_limit)) ||
        !step("limit", tipcDispatchOut(&ov->sess, Vi2Sess_GetNotificationLimit, notify_limit)))
        return false;
    if (notify_limit > 0x3ff)
        notify_limit = 0x3ff;
    if (!step("event", tipcDispatchIn(&ov->sess, Vi2Sess_GetNotificationEvent, notify_limit,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy }, .out_handles = &ov->event)))
        return false;
    ov->have_event = true;

    const struct { u64 name; u32 notif; } NX_PACKED open = { ov->display, 1 };
    if (!step("display", tipcDispatchIn(&ov->sess, Vi2Sess_OpenDisplay, open)))
        return false;
    ov->display_open = true;

    const struct { u64 id; u32 destroyed, available; } create = { ov->layer, 2, 3 };
    if (!step("layer", tipcDispatchIn(&ov->sess, Vi2Sess_RegisterClientState, create)))
        return false;
    ov->client_ready = true;

    const struct { u64 id, display; } attach = { ov->layer, ov->display };
    if (!step("attach", tipcDispatchIn(&ov->sess, Vi2Sess_BindClientDisplay, attach)))
        return false;
    ov->display_bound = true;

    const struct { u64 display, endpoint, layer; } select = { ov->display, ov->endpoint, ov->layer };
    if (!step("select", tipcDispatchIn(&ov->sess, Vi2Sess_OpenEndpoint, select)))
        return false;
    ov->endpoint_open = true;

    Vi2PresentOptions options;
    Vi2PresentBuffer present = { .client = ov->layer, .slot = 0, .image_id = 1 };
    Vi2PresentReply reply = {0};
    vi2MakeBasicPresentOptions(&options, IMG_W, IMG_H, armGetSystemTick());
    memcpy(&present.options, &options, sizeof(options));
    return step("present", tipcDispatchInOut(&ov->sess, Vi2Sess_PresentClientBuffer, present, reply));
}

static bool show_filter(PadState *pad)
{
    Overlay ov;
    bool remake = false;

    if (overlay_open(&ov))
        remake = run_filter(pad);
    overlay_close(&ov);
    return remake;
}

#pragma endregion

// main (wow enserio?¿)
int main(void)
{
    Handle ready = INVALID_HANDLE;
    Result rc = pluginRuntimeInitialize(&ready);
    if (R_FAILED(rc))
        return rc;

    log_init();
    bool hid_ok = R_SUCCEEDED(hidInitialize());

    PadState pad;
    if (hid_ok) {
        padConfigureInput(8, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt);
        padInitializeDefault(&pad);
    }

    bool sys_ok = R_SUCCEEDED(hidsysInitialize()) &&
                  R_SUCCEEDED(hidsysActivateHomeButton()) &&
                  R_SUCCEEDED(hidsysActivateSleepButton());

    svcSignalEvent(ready);

    LOG("arranque hid %d botones %d color 0x%08x\n", hid_ok, sys_ok, (u32)COLOR);

    while (true) {
        if (hid_ok && sys_ok && combo_pressed(&pad)) {
            LOG("combo\n");
            while (show_filter(&pad))
                svcSleepThread(DOCK_WAIT_NS);
        }
        svcSleepThread(50000000ULL);
    }

    pluginRuntimeExit();
    return 0;
}
