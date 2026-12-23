#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <switch2/services/vi2.h>
#include <kaihen/plugin.h>

u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;

void __appInit(void) {}
void __appExit(void) {}

// Secuencia vi2 adaptada de libultrahand (vi2_surface.cpp), (c) 2026 ppkantorski, GPLv2.
#define CLIENT_ID 0x4E58324EULL
#define PROC_KEY  0x4E58324E00000001ULL
#define LAYER_ID  0x4E58324E00000001ULL
#define IMG_W     64
#define IMG_H     36
#define IMG_PITCH 256
#define IMG_SIZE  0x3000
#define COLOR     RGBA8(212, 160, 32, 90)
#define TEST_TICKS 200 // 200 x 50 ms = 10 s

typedef struct {
    u32 slot, base_image_id;
    u8 desc[128];
    u32 flags, count;
    u64 base_addr, end_addr;
    u32 nvmap_id;
    u64 extra;
} __attribute__((packed)) RegisterImages;
_Static_assert(sizeof(RegisterImages) == 172, "cmd 241 = 172 bytes");

typedef struct {
    u64 layer;
    u32 slot, image_id;
    Vi2PresentOptions options;
    Vi2Dependency producer;
} PresentIn;
_Static_assert(sizeof(PresentIn) == 96, "cmd 229 = 96 bytes");

typedef struct {
    u64 slots;
    Vi2Dependency release;
} PresentOut;

static bool step(FILE *f, const char *name, Result rc)
{
    fprintf(f, "%s %s 0x%x\n", name, R_SUCCEEDED(rc) ? "ok" : "fail", rc);
    fflush(f);
    return R_SUCCEEDED(rc);
}

static bool combo_pressed(PadState *pad)
{
    const u64 combo = HidNpadButton_L | HidNpadButton_R | HidNpadButton_Down;
    padUpdate(pad);
    return (padGetButtons(pad) & combo) == combo && (padGetButtonsDown(pad) & combo);
}

static u64 screen_pid(void)
{
    u64 pid = 0;
    if (R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) && pid)
        return pid;
    if (R_SUCCEEDED(pmdmntGetProcessId(&pid, 0x0400000000000072ULL)) && pid)
        return pid;
    if (R_SUCCEEDED(pmdmntGetProcessId(&pid, 0x0400000000001000ULL)))
        return pid;
    return 0;
}

static Result route(TipcService *m2, const char *screen, u64 id)
{
    const struct { u64 screen, kind, id; } in = { smServiceNameToU64(smEncodeName(screen)), 1, id };
    return tipcDispatchIn(m2, 521, in);
}

static void show_until_off(FILE *f, PadState *pad)
{
    TipcService root = {0}, m2 = {0};
    Handle h = INVALID_HANDLE;
    const u32 selector = 0x8001, enable = 2, disable = 1;

    if (!step(f, "pm", pmdmntInitialize()))
        return;
    u64 pid = screen_pid();
    fprintf(f, "pid %lu\n", pid);
    if (!pid || !step(f, "m2 sm", smGetServiceOriginal(&h, smEncodeName("vi2:m2"))))
        goto close_pm;
    tipcCreate(&root, h);
    if (!step(f, "m2", tipcDispatchIn(&root, 1, selector, .out_num_objects = 1, .out_objects = &m2)))
        goto close_root;

    if (step(f, "screen1", route(&m2, "screen1", CLIENT_ID)) &&
        step(f, "screen2", route(&m2, "screen2", CLIENT_ID)) &&
        step(f, "screen0", route(&m2, "screen0", pid))) {
        if (step(f, "enable", tipcDispatchIn(&m2, 526, enable))) {
            for (int i = 0; i < TEST_TICKS && !combo_pressed(pad); i++) {
                u64 now = i % 5 ? pid : screen_pid();
                if (now && now != pid && R_SUCCEEDED(route(&m2, "screen0", now)))
                    pid = now;
                svcSleepThread(50000000ULL);
            }
        }
        step(f, "disable", tipcDispatchIn(&m2, 526, disable));
    }
    tipcClose(&m2);
close_root:
    tipcClose(&root);
close_pm:
    pmdmntExit();
}

static void show_filter(FILE *f, PadState *pad)
{
    TipcService root = {0}, grv = {0}, uqs = {0};
    Handle h = INVALID_HANDLE, event = INVALID_HANDLE;
    u32 slot = 0, nvmap = 0, max_slot = 0, limit = 0, selector = 7;
    u64 key = PROC_KEY, layer = LAYER_ID, display = smServiceNameToU64(smEncodeName("overlay"));
    const u64 endpoint = smServiceNameToU64(smEncodeName("default"));

    if (!step(f, "sm", smGetServiceOriginal(&h, smEncodeName("vi2:v"))))
        return;
    tipcCreate(&root, h);
    if (!step(f, "grv", tipcDispatchIn(&root, 1, selector, .out_num_objects = 1, .out_objects = &grv)))
        goto close_root;

    const struct { u64 key; u32 mode; } __attribute__((packed)) bind = { key, 0 };
    if (!step(f, "bind", tipcDispatchIn(&grv, 321, bind, .in_num_handles = 1, .in_handles = { CUR_PROCESS_HANDLE })))
        goto close_grv;

    const struct { u64 id, flags; } client = { CLIENT_ID, 0 };
    if (!step(f, "client", tipcDispatchInOut(&grv, 101, client, slot, .out_num_objects = 1, .out_objects = &uqs)))
        goto unbind;

    u32 *img = aligned_alloc(0x1000, IMG_SIZE);
    if (!img) {
        fputs("mem fail\n", f);
        goto destroy_client;
    }
    for (u32 i = 0; i < IMG_SIZE / 4; i++)
        img[i] = COLOR;
    armDCacheFlush(img, IMG_SIZE);

    const struct { u64 key, addr, size; } map = { key, (u64)img, IMG_SIZE };
    if (!step(f, "nvmap", tipcDispatchInOut(&grv, 323, map, nvmap))) {
        free(img);
        goto destroy_client;
    }

    RegisterImages reg = {
        .slot = slot, .base_image_id = 1, .count = 1, .nvmap_id = nvmap,
        .base_addr = (u64)nvmap << 32,
        .end_addr = ((u64)nvmap << 32) | (IMG_SIZE - 1),
    };
    const u64 size_desc = 0x402ULL | ((u64)(IMG_W - 1) << 32) | ((u64)(IMG_H - 1) << 48);
    const u32 stride = IMG_SIZE;
    const u64 plane[2] = { 0xE4030601ULL, IMG_PITCH };
    memcpy(reg.desc, &size_desc, 8);
    memcpy(reg.desc + 0x0C, &stride, 4);
    memcpy(reg.desc + 0x18, plane, 16);
    if (!step(f, "image", tipcDispatchIn(&grv, 241, reg)))
        goto free_nvmap;

    if (!step(f, "slots", tipcDispatchOut(&uqs, 3, max_slot)) ||
        !step(f, "limit", tipcDispatchOut(&uqs, 1, limit)))
        goto free_nvmap;
    if (limit > 0x3ff)
        limit = 0x3ff;
    if (!step(f, "event", tipcDispatchIn(&uqs, 11, limit,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy }, .out_handles = &event)))
        goto free_nvmap;

    const struct { u64 name; u32 notif; } __attribute__((packed)) open = { display, 1 };
    if (!step(f, "display", tipcDispatchIn(&uqs, 101, open)))
        goto close_event;

    const struct { u64 id; u32 destroyed, available; } create = { layer, 2, 3 };
    if (!step(f, "layer", tipcDispatchIn(&uqs, 201, create)))
        goto close_display;

    const struct { u64 id, display; } attach = { layer, display };
    if (!step(f, "attach", tipcDispatchIn(&uqs, 251, attach)))
        goto close_layer;

    const struct { u64 display, endpoint, layer; } select = { display, endpoint, layer };
    if (step(f, "select", tipcDispatchIn(&uqs, 111, select))) {
        PresentIn in = { .layer = layer, .slot = 0, .image_id = 1 };
        PresentOut out = {0};
        vi2MakeBasicPresentOptions(&in.options, IMG_W, IMG_H, armGetSystemTick());
        if (step(f, "present", tipcDispatchInOut(&uqs, 229, in, out)))
            show_until_off(f, pad);

        const struct { u64 display, endpoint; } clear = { display, endpoint };
        step(f, "clear", tipcDispatchIn(&uqs, 112, clear));
    }
    step(f, "detach", tipcDispatchIn(&uqs, 252, layer));

close_layer:
    step(f, "close layer", tipcDispatchIn(&uqs, 202, layer));
close_display:
    step(f, "close display", tipcDispatchIn(&uqs, 102, display));
close_event:
    svcCloseHandle(event);
free_nvmap:;
    const struct { u64 key; u32 id; } __attribute__((packed)) unmap = { key, nvmap };
    if (step(f, "free nvmap", tipcDispatchIn(&grv, 324, unmap)))
        free(img);
destroy_client:
    step(f, "destroy client", tipcDispatchIn(&grv, 102, slot));
    tipcClose(&uqs);
unbind:
    step(f, "unbind", tipcDispatchIn(&grv, 322, key));
close_grv:
    tipcClose(&grv);
close_root:
    tipcClose(&root);
    fputs("fin\n", f);
}

int main(void)
{
    Handle ready = INVALID_HANDLE;
    Result rc = pluginRuntimeInitialize(&ready);
    if (R_FAILED(rc))
        return rc;

    bool fs_ok = R_SUCCEEDED(fsInitialize()) && R_SUCCEEDED(fsdevMountSdmc());
    bool hid_ok = R_SUCCEEDED(hidInitialize());

    PadState pad;
    if (hid_ok) {
        padConfigureInput(8, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt);
        padInitializeDefault(&pad);
    }

    svcSignalEvent(ready);

    while (true) {
        if (fs_ok && hid_ok && combo_pressed(&pad)) {
            FILE *f = fopen("sdmc:/kaihen/plugins/nightx2/vi2.txt", "w");
            if (f) {
                show_filter(f, &pad);
                fclose(f);
            }
        }
        svcSleepThread(50000000ULL);
    }

    pluginRuntimeExit();
    return 0;
}
