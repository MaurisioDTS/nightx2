#include <stdio.h>
#include <switch.h>
#include <kaihen/plugin.h>

u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;

void __appInit(void) {}
void __appExit(void) {}

static void write_state(bool on)
{
    FILE *f = fopen("sdmc:/kaihen/plugins/nightx2/state.txt", "w");
    if (!f)
        return;
    fputs(on ? "on\n" : "off\n", f);
    fclose(f);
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

    if (fs_ok)
        write_state(false);

    bool on = false;
    const u64 combo = HidNpadButton_L | HidNpadButton_R | HidNpadButton_Down;

    while (true) {
        if (hid_ok) {
            padUpdate(&pad);
            if ((padGetButtons(&pad) & combo) == combo && (padGetButtonsDown(&pad) & combo)) {
                on = !on;
                if (fs_ok)
                    write_state(on);
            }
        }
        svcSleepThread(50000000ULL);
    }

    pluginRuntimeExit();
    return 0;
}
