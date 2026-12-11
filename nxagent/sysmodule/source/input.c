// A virtual Pro Controller (hiddbg HDLS). It shows up as one more controller:
// the HOME menu and hbmenu take input from any of them.
#include "nxagent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool g_attached;
static HiddbgHdlsSessionId g_session;
static HiddbgHdlsHandle g_handle;
static HiddbgHdlsState g_state;
static u8 g_workmem[0x1000] __attribute__((aligned(0x1000)));

typedef struct {
    const char* name;
    u64 mask;
} ButtonName;

static const ButtonName kButtons[] = {
    {"A", HidNpadButton_A},          {"B", HidNpadButton_B},
    {"X", HidNpadButton_X},          {"Y", HidNpadButton_Y},
    {"LSTICK", HidNpadButton_StickL}, {"RSTICK", HidNpadButton_StickR},
    {"L", HidNpadButton_L},          {"R", HidNpadButton_R},
    {"ZL", HidNpadButton_ZL},        {"ZR", HidNpadButton_ZR},
    {"PLUS", HidNpadButton_Plus},    {"MINUS", HidNpadButton_Minus},
    {"LEFT", HidNpadButton_Left},    {"UP", HidNpadButton_Up},
    {"RIGHT", HidNpadButton_Right},  {"DOWN", HidNpadButton_Down},
    {"HOME", HiddbgNpadButton_Home}, {"CAPTURE", HiddbgNpadButton_Capture},
};

// "A+R" or "A,R"; empty means no button. Returns false on an unknown name.
static bool parse_buttons(const char* text, u64* out, char* bad, size_t bad_cap) {
    *out = 0;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", text);
    char* save = NULL;
    for (char* tok = strtok_r(tmp, "+,", &save); tok; tok = strtok_r(NULL, "+,", &save)) {
        bool found = false;
        for (size_t i = 0; i < sizeof(kButtons) / sizeof(kButtons[0]); i++) {
            if (strcasecmp(tok, kButtons[i].name) == 0) {
                *out |= kButtons[i].mask;
                found = true;
                break;
            }
        }
        if (!found) {
            snprintf(bad, bad_cap, "%s", tok);
            return false;
        }
    }
    return true;
}

static bool attach(Conn* c) {
    if (g_attached) return true;
    Result rc = hiddbgInitialize();
    if (R_FAILED(rc)) {
        if (c) reply_err(c, rc, "could not open hid:dbg");
        return false;
    }
    rc = hiddbgAttachHdlsWorkBuffer(&g_session, g_workmem, sizeof(g_workmem));
    if (R_FAILED(rc)) {
        hiddbgExit();
        if (c) reply_err(c, rc, "hiddbgAttachHdlsWorkBuffer");
        return false;
    }
    HiddbgHdlsDeviceInfo info = {0};
    info.deviceType = HidDeviceType_FullKey3;
    info.npadInterfaceType = HidNpadInterfaceType_Bluetooth;
    info.singleColorBody = RGBA8_MAXALPHA(0x30, 0x30, 0x30);
    info.singleColorButtons = RGBA8_MAXALPHA(0xE0, 0xE0, 0xE0);
    info.colorLeftGrip = RGBA8_MAXALPHA(0x00, 0x80, 0xFF);
    info.colorRightGrip = RGBA8_MAXALPHA(0xFF, 0x40, 0x40);
    rc = hiddbgAttachHdlsVirtualDevice(&g_handle, &info);
    if (R_FAILED(rc)) {
        hiddbgReleaseHdlsWorkBuffer(g_session);
        hiddbgExit();
        if (c) reply_err(c, rc, "hiddbgAttachHdlsVirtualDevice");
        return false;
    }
    memset(&g_state, 0, sizeof(g_state));
    g_state.battery_level = 4;
    g_state.flags = BIT(0);  // powered
    hiddbgSetHdlsState(g_handle, &g_state);
    g_attached = true;
    agent_log("virtual controller attached");
    // The system takes a moment to assign a new controller; input sent
    // before that is lost.
    svcSleepThread(500000000ULL);
    return true;
}

static void release(void) {
    if (!g_attached) return;
    hiddbgDetachHdlsVirtualDevice(g_handle);
    hiddbgReleaseHdlsWorkBuffer(g_session);
    hiddbgExit();
    g_attached = false;
    agent_log("virtual controller detached");
}

// The state pushed to the virtual controller. After the console sleeps, hid
// forgets the device and every push fails (0x1c24ca): attach a new one,
// keeping the buttons held, and push again.
static Result push_state(void) {
    Result rc = hiddbgSetHdlsState(g_handle, &g_state);
    if (R_SUCCEEDED(rc)) return rc;
    agent_log("virtual controller lost (0x%x), attaching again", rc);
    HiddbgHdlsState keep = g_state;
    release();
    if (!attach(NULL)) return rc;
    g_state.buttons = keep.buttons;
    g_state.analog_stick_l = keep.analog_stick_l;
    g_state.analog_stick_r = keep.analog_stick_r;
    return hiddbgSetHdlsState(g_handle, &g_state);
}

// HOLD [buttons]: the buttons held from now on (none releases everything).
void cmd_hold(Conn* c, int argc, char** argv) {
    u64 mask = 0;
    char bad[64];
    if (argc > 1 && !parse_buttons(argv[1], &mask, bad, sizeof(bad))) {
        reply_err(c, 0, "unknown button %s", bad);
        return;
    }
    if (!attach(c)) return;
    g_state.buttons = mask;
    Result rc = push_state();
    if (R_FAILED(rc))
        reply_err(c, rc, "hiddbgSetHdlsState");
    else
        reply_ok(c, NULL, 0);
}

// PRESS buttons [ms=100]: added to what is held, then released. Waits 50 ms
// after, so back-to-back presses read as separate.
void cmd_press(Conn* c, int argc, char** argv) {
    u64 mask = 0;
    char bad[64];
    if (!parse_buttons(argv[1], &mask, bad, sizeof(bad))) {
        reply_err(c, 0, "unknown button %s", bad);
        return;
    }
    u64 ms = argc > 2 ? strtoull(argv[2], NULL, 0) : 100;
    if (ms > 30000) ms = 30000;
    if (!attach(c)) return;
    u64 before = g_state.buttons;
    g_state.buttons = before | mask;
    Result rc = push_state();
    svcSleepThread(ms * 1000000ULL);
    g_state.buttons = before;
    push_state();
    svcSleepThread(50000000ULL);
    if (R_FAILED(rc))
        reply_err(c, rc, "hiddbgSetHdlsState");
    else
        reply_ok(c, NULL, 0);
}

// STICK L|R x y: -32767..32767 on each axis; stays until changed.
void cmd_stick(Conn* c, int argc, char** argv) {
    (void)argc;
    HidAnalogStickState s = {
        .x = (s32)strtol(argv[2], NULL, 0),
        .y = (s32)strtol(argv[3], NULL, 0),
    };
    if (!attach(c)) return;
    if (strcasecmp(argv[1], "L") == 0)
        g_state.analog_stick_l = s;
    else if (strcasecmp(argv[1], "R") == 0)
        g_state.analog_stick_r = s;
    else {
        reply_err(c, 0, "stick is L or R");
        return;
    }
    Result rc = push_state();
    if (R_FAILED(rc))
        reply_err(c, rc, "hiddbgSetHdlsState");
    else
        reply_ok(c, NULL, 0);
}

void cmd_detach(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    release();
    reply_ok(c, NULL, 0);
}
