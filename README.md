# nightx2

*night filter for Switch 2 (as a kaiHEN plugin)*
tested on 23.0.0 on 20261201 (and up). not on 1.0.0 yet (spare me some time bruv :sob:)

<img width="1280" height="720" alt="nightx2" src="https://github.com/user-attachments/assets/83872590-076e-4230-a9ee-b8ca78cd45de" />

> **DISCLAIMER:** this is ULTRA EXPERIMENTAL. if something goes wrong, it can cover system overlays, or hang the console OR EVEN BRICK YOUR CONSOLE. use it at your own risk. IM NOT RESPONSIBLE FOR ANY DAMAGE, FAILURE, HEADACHE, DISMEMBERMENT, ANXIETY OR ELSE.
*hubieras estudiado*. (not in reality, i've been testing and it works pretty fine actually, but still i wont be responsible for any bricked switch)

## what is this for

it warms and dims the screen so you can play at night without burning your eyes.

this is not a regular homebrew nro: it is an `.nso` that kaiHEN starts at boot. `L + R + Down` turns the filter on and off.

it is still **work in progress**. the tint shows up and the combo works, but a few things are unfinished (see known issues) (<-- VERY IMPORTANT).

## usage

1. copy `nightx2.nso` to `/kaihen/plugins/` on the sd card.
2. reboot the console so kaiHEN loads it.
3. press `L + R + Down` to turn the filter on.
4. the same combo turns it off.

while the filter is on, it steps aside for a bit if you press HOME, capture, change controllers, or switch apps. on dock/undock it tries to recreate the layer.

## known issues

things that have already shown up, and should not be sold as “done”:

- launching a Switch 1 LayeredFS games with the filter on ****WILL**** hang your console, forcing you to force restart.
- video capture gets disabled. while the filter is running the console cant record video (but screenshots works fine)
- some system layers do not show while the filter is on (changing volume or configuring HDR in settings)
- in Switch 2 games the tint sometimes turns off and does not come back until you leave to the menu.

## color and intensity

in `plugin/source/main.c`:

```c
#define COLOR     RGBA8(120, 72, 0, 64)
```

alpha controls intensity. `64` is the current default.

## requirements

- Switch 2 with kaiHEN-20261201 (at least)
- to use it: just the `.nso`
- to build it:
  - [devkitPro](https://devkitpro.org/) with the Switch gcc
  - ounce-devkit / libounce (vi2, hid, pm, pdm…)
  - kaiHEN libs in `vendor/kaihen`

## building

the plugin lives in `plugin/`. the root `Makefile` also builds a test `nightx2.nro`; the one you install is the plugin.

release (no log):

```bash
make -C plugin
```

debug (writes `sdmc:/kaihen/plugins/nightx2/log.txt`):

```bash
make -C plugin DEBUG=1
```

the release `.nso` lands in `plugin/nightx2.nso`. the debug one lands in `plugin/debug/nightx2.nso`.

`DEVKITPRO` has to point at the devkit that actually has the compiler. if it only points at ounce-devkit, `make` will not find gcc.


## layout

```text
nightx2/
├── plugin/
│   ├── source/main.c    # the actual filter
│   └── Makefile
├── source/main.c        # test nro (fullscreen framebuffer)
├── vendor/kaihen/       # plugin headers and lib
└── Makefile
```

## built with

- C
- kaiHEN (plugin framework)
- libounce / vi2
- devkitPro

## possible improvements

some ideas, im not promising anything:

- intensity steps (`L+R+Up` / `L+R+Down`)
- fade-in when turning it on
- debug panic combo, to release vi2 and kill the plugin
- stop interfering with video capture
- coexist better with system layers

## acknowledgements

- kaiHEN, for the plugin framework
- switch2brew, for the Switch 2 tools
- devkitPro, for the compiler
- ppkantorski, for the `vi2_surface` inspiration

## author

- **me**

## license

*🚨 HAPPY OUTLOOK OUTAGE to all who celebrate 🙏🍑 Microsoft is on its KNEES 😩 and I’m about to take a lunch break so long it needs its own calendar invite 🥪💦 My boss said “are you getting my emails?” 📧 and I said “I’m getting absolutely NOTHING today and honestly that’s how I like it” 😌🫦 So close those spreadsheets 📊, spread those CHEEKS on the couch 🍑🛋️, and let Microsoft edge the entire workforce with “Trying to connect…” 🔄🥵*

---

*<!-- TODO: a closing line in the style of your other readmes, or delete this -->*
