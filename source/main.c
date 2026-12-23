#include <switch.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    NWindow *win = nwindowGetDefault();
    u32 width = 0;
    u32 height = 0;
    nwindowGetDimensions(win, &width, &height);

    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, width, height, PIXEL_FORMAT_RGBA_8888, 2)))
        return 1;
    if (R_FAILED(framebufferMakeLinear(&fb))) {
        framebufferClose(&fb);
        return 1;
    }

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    const u32 filter = RGBA8_MAXALPHA(212, 160, 32);

    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
            break;

        u32 stride = 0;
        u32 *pixels = (u32 *)framebufferBegin(&fb, &stride);
        if (pixels) {
            u32 stride_px = stride / sizeof(u32);
            for (u32 y = 0; y < height; y++) {
                for (u32 x = 0; x < width; x++)
                    pixels[y * stride_px + x] = filter;
            }
            framebufferEnd(&fb);
        }
    }

    framebufferClose(&fb);
    return 0;
}
