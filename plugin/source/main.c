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

// ================
//  tint here!!!!1!
#define COLOR     RGBA8(120, 72, 0, 64)
// the alpha controlls the intensity of the filter.
// be aware: alpha on 0 will disable the tint and 128 or higher will put a giant orange square on your screen.
// 48 is a nice value atleast for me. the other 

#define TICK_NS    20000000ULL
#define WAIT_TICKS 150  // 3s
#define DOCK_WAIT_NS 6000000000ULL // 6s. still in debug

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

static u64 app_pid(void)
{
    u64 pid = 0;
    return R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) ? pid : 0;
}

static u64 home_pid(void)
{
    u64 pid = 0;
    if (R_SUCCEEDED(pmdmntGetProcessId(&pid, 0x0400000000000072ULL)) && pid)
        return pid;
    return R_SUCCEEDED(pmdmntGetProcessId(&pid, 0x0400000000001000ULL)) ? pid : 0;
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

static Result route(TipcService *m2, const char *screen, u64 id)
{
    const struct { u64 screen, kind, id; } in = { smServiceNameToU64(smEncodeName(screen)), 1, id };
    return tipcDispatchIn(m2, 521, in);
}

static bool set_route(TipcService *m2, u64 pid)
{
    const u32 mode = pid ? 2 : 1;
    LOG("pid %lu\n", pid);
    if (pid && !step("screen0", route(m2, "screen0", pid)))
        return false;
    return step(pid ? "enable" : "disable", tipcDispatchIn(m2, 526, mode));
}

// debug aun. true si cambio el dock y hay que crear la capa otra vez.
static bool filter_loop(TipcService *m2, PadState *pad)
{
    HidHomeButtonState home;
    HidSleepButtonState power;
    HidCaptureButtonState capture;
    const int dock = dock_mode();
    u64 app = app_pid(), shown = 0;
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

        const u64 now = i % 10 ? app : app_pid();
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
            want = !app ? home_pid() : app_in_front(app) ? app : 0;
        }
        if (want != shown) {
            shown = want;
            if (!set_route(m2, want))
                break;
        }
        svcSleepThread(TICK_NS);
    }
    if (shown)
        set_route(m2, 0);
    return remake;
}

static bool run_filter(PadState *pad)
{
    TipcService root = {0}, m2 = {0};
    Handle h = INVALID_HANDLE;
    const u32 selector = 0x8001;
    bool remake = false;

    if (!step("pm", pmdmntInitialize()))
        return false;
    if (!step("pdm", pdmqryInitialize()))
        goto close_pm;
    if (!step("m2 sm", smGetServiceOriginal(&h, smEncodeName("vi2:m2"))))
        goto close_pdm;
    tipcCreate(&root, h);
    if (!step("m2", tipcDispatchIn(&root, 1, selector, .out_num_objects = 1, .out_objects = &m2)))
        goto close_root;

    if (step("screen1", route(&m2, "screen1", CLIENT_ID)) &&
        step("screen2", route(&m2, "screen2", CLIENT_ID)))
        remake = filter_loop(&m2, pad);

    tipcClose(&m2);
close_root:
    tipcClose(&root);
close_pdm:
    pdmqryExit();
close_pm:
    pmdmntExit();
    return remake;
}

static bool show_filter(PadState *pad)
{
    bool remake = false;
    TipcService root = {0}, grv = {0}, uqs = {0};
    Handle h = INVALID_HANDLE, event = INVALID_HANDLE;
    u32 slot = 0, nvmap = 0, max_slot = 0, limit = 0, selector = 7;
    u64 key = PROC_KEY, layer = LAYER_ID, display = smServiceNameToU64(smEncodeName("overlay"));
    const u64 endpoint = smServiceNameToU64(smEncodeName("default"));

    if (!step("sm", smGetServiceOriginal(&h, smEncodeName("vi2:v"))))
        return false;
    tipcCreate(&root, h);
    if (!step("grv", tipcDispatchIn(&root, 1, selector, .out_num_objects = 1, .out_objects = &grv)))
        goto close_root;

    tipcDispatchIn(&grv, 322, key);  // drop key if kaihen reloads. otherwise fails but doesnt matter.

    const struct { u64 key; u32 mode; } __attribute__((packed)) bind = { key, 0 };
    if (!step("bind", tipcDispatchIn(&grv, 321, bind, .in_num_handles = 1, .in_handles = { CUR_PROCESS_HANDLE })))
        goto close_grv;

    const struct { u64 id, flags; } client = { CLIENT_ID, 0 };
    if (!step("client", tipcDispatchInOut(&grv, 101, client, slot, .out_num_objects = 1, .out_objects = &uqs)))
        goto unbind;

    u32 *img = aligned_alloc(0x1000, IMG_SIZE);
    if (!img) {
        LOG("mem fail\n");
        goto destroy_client;
    }
    // premultiplied alpha for vi2
    const u32 a = (u32)(COLOR) >> 24;
    const u32 px = RGBA8(((COLOR) & 0xff) * a / 255,
                         (((COLOR) >> 8) & 0xff) * a / 255,
                         (((COLOR) >> 16) & 0xff) * a / 255,
                         a);
    for (u32 i = 0; i < IMG_SIZE / 4; i++)
        img[i] = px;
    armDCacheFlush(img, IMG_SIZE);

    const struct { u64 key, addr, size; } map = { key, (u64)img, IMG_SIZE };
    if (!step("nvmap", tipcDispatchInOut(&grv, 323, map, nvmap))) {
        free(img);
        goto destroy_client;
    }

    OverlayImageDesc image;
    memset(&image, 0, sizeof(image));
    image.format = 0x402;
    image.width_minus_one = IMG_W - 1;
    image.height_minus_one = IMG_H - 1;
    image.plane_bytes = IMG_SIZE;
    image.attr0 = 0xE4030601;
    image.row_stride = IMG_PITCH;

    Vi2BufferRegister reg;
    memset(&reg, 0, sizeof(reg));
    reg.client = slot;
    reg.image_id = 1;
    memcpy(&reg.image, &image, sizeof(image));
    reg.count = 1;
    reg.nvmap = nvmap;
    reg.map_begin = (u64)nvmap << 32;
    reg.map_end = reg.map_begin | (IMG_SIZE - 1);
    if (!step("image", tipcDispatchIn(&grv, 241, reg)))
        goto free_nvmap;

    if (!step("slots", tipcDispatchOut(&uqs, 3, max_slot)) ||
        !step("limit", tipcDispatchOut(&uqs, 1, limit)))
        goto free_nvmap;
    if (limit > 0x3ff)
        limit = 0x3ff;
    if (!step("event", tipcDispatchIn(&uqs, 11, limit,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy }, .out_handles = &event)))
        goto free_nvmap;

    const struct { u64 name; u32 notif; } __attribute__((packed)) open = { display, 1 };
    if (!step("display", tipcDispatchIn(&uqs, 101, open)))
        goto close_event;

    const struct { u64 id; u32 destroyed, available; } create = { layer, 2, 3 };
    if (!step("layer", tipcDispatchIn(&uqs, 201, create)))
        goto close_display;

    const struct { u64 id, display; } attach = { layer, display };
    if (!step("attach", tipcDispatchIn(&uqs, 251, attach)))
        goto close_layer;

    const struct { u64 display, endpoint, layer; } select = { display, endpoint, layer };
    if (step("select", tipcDispatchIn(&uqs, 111, select))) {
        Vi2PresentOptions options;
        Vi2PresentBuffer in = { .client = layer, .slot = 0, .image_id = 1 };
        Vi2PresentReply out = {0};
        vi2MakeBasicPresentOptions(&options, IMG_W, IMG_H, armGetSystemTick());
        memcpy(&in.options, &options, sizeof(options));
        if (step("present", tipcDispatchInOut(&uqs, 229, in, out)))
            remake = run_filter(pad);

        const struct { u64 display, endpoint; } clear = { display, endpoint };
        step("clear", tipcDispatchIn(&uqs, 112, clear));
    }
    step("detach", tipcDispatchIn(&uqs, 252, layer));

close_layer:
    step("close layer", tipcDispatchIn(&uqs, 202, layer));
close_display:
    step("close display", tipcDispatchIn(&uqs, 102, display));
close_event:
    svcCloseHandle(event);
free_nvmap:;
    const struct { u64 key; u32 id; } __attribute__((packed)) unmap = { key, nvmap };
    if (step("free nvmap", tipcDispatchIn(&grv, 324, unmap)))
        free(img);
destroy_client:
    step("destroy client", tipcDispatchIn(&grv, 102, slot));
    tipcClose(&uqs);
unbind:
    step("unbind", tipcDispatchIn(&grv, 322, key));
close_grv:
    tipcClose(&grv);
close_root:
    tipcClose(&root);
    LOG("fin\n");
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
