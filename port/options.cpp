/* The settings a player can change (options.h). */
#include "options.h"
#include "ps3emu/ps3_settings.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char* const k_onoff[] = { "off", "on" };
static const char* const k_rscale[] = { "1", "1.3333", "2", "native" };
static const char* const k_rscale_n[] = { "1080p, as the games draw", "1440p", "4K", "The window's size" };
static const char* const k_shres[] = { "1", "2", "4" };
static const char* const k_shres_n[] = { "As the games draw them", "2x", "4x" };
static const char* const k_scale[] = { "bilinear", "sharp", "fsr1", "fsr3" };
static const char* const k_scale_n[] = { "Bilinear", "Sharp bilinear", "AMD FSR 1", "AMD FSR 3.1 / 4.1" };
static const char* const k_fsrv[] = { "auto", "3.1" };
static const char* const k_fsrv_n[] = { "The newest the card takes", "FSR 3.1" };
static const char* const k_level[] = { "off", "low", "medium", "high", "max" };
static const char* const k_level_n[] = { "Off", "Low", "Medium", "High", "Max" };
static const char* const k_aa[] = { "off", "smaa" };
static const char* const k_aa_n[] = { "Off", "SMAA" };
static const char* const k_aniso[] = { "game", "2", "4", "8", "16" };
static const char* const k_aniso_n[] = { "As the games set it", "2x", "4x", "8x", "16x" };
static const char* const k_mode[] = { "windowed", "borderless" };
static const char* const k_mode_n[] = { "Windowed", "Borderless fullscreen" };
static const char* const k_size[] = { "1280x720", "1600x900", "1920x1080", "2560x1080", "2560x1440", "3440x1440", "3840x2160" };
static const char* const k_size_n[] = { "1280 x 720", "1600 x 900", "1920 x 1080", "2560 x 1080", "2560 x 1440", "3440 x 1440", "3840 x 2160" };
static const char* const k_fps[] = { "off", "title", "overlay" };
static const char* const k_fps_n[] = { "Off", "In the title bar", "On screen" };
static const char* const k_dev[] = { "auto", "pad", "keyboard" };
static const char* const k_dev_n[] = { "Controller and keyboard", "Controller only", "Keyboard only" };
static const char* const k_dz[] = { "0.10", "0.15", "0.20", "0.24", "0.30", "0.35", "0.40" };
static const char* const k_dz_n[] = { "10%", "15%", "20%", "24%", "30%", "35%", "40%" };
static const char* const k_enter[] = { "cross", "circle" };
static const char* const k_enter_n[] = { "Cross", "Circle" };
static const char* const k_icons[] = { "auto", "playstation", "xbox", "nintendo", "keyboard" };
static const char* const k_icons_n[] = { "The device in use", "PlayStation", "Xbox", "Nintendo", "Keyboard" };
static const char* const k_lang[] = { "auto", "en", "fr", "es" };
static const char* const k_lang_n[] = { "Windows language", "English", "French", "Spanish" };
static const char* const k_after[] = { "return", "close" };
static const char* const k_after_n[] = { "Back to the launcher", "Close it too" };
static const char* const k_taken[] = { "1", "0.5", "0.25", "0" };
static const char* const k_taken_n[] = { "As in the game", "Half", "A quarter", "None" };
static const char* const k_dealt[] = { "1", "2", "5", "kill" };
static const char* const k_dealt_n[] = { "As in the game", "2x", "5x", "One hit" };
static const char* const k_gain[] = { "1", "2", "3", "5", "10" };
static const char* const k_gain_n[] = { "As in the game", "2x", "3x", "5x", "10x" };
static const char* const k_qte[] = { "off", "mash", "all" };
static const char* const k_qte_n[] = { "Off", "Repeated presses only", "All" };
static const char* const k_uilang[] = { "auto", "en", "id" };
static const char* const k_uilang_n[] = { "Windows language", "English", "Bahasa Indonesia" };

#define LIST(v, n) v, n, (int)(sizeof v / sizeof v[0])
#define SWITCH k_onoff, 0, 2
static const Option k_options[] = {
    { OPT_GRAPHICS, "graphics", "render_scale", "1", 1, "Internal resolution",
      "What the scene is drawn at. Higher is sharper and costs the graphics card more.", LIST(k_rscale, k_rscale_n) },
    { OPT_GRAPHICS, "graphics", "shadow_resolution", "1", 1, "Shadow resolution",
      "Shadow maps drawn larger: finer shadow edges.", LIST(k_shres, k_shres_n) },
    { OPT_GRAPHICS, "graphics", "scaling", "bilinear", 0, "Scaling",
      "How the picture is scaled to the window. FSR 3.1 / 4.1: the smoothest edges, much more work for the graphics card.",
      LIST(k_scale, k_scale_n) },
    { OPT_GRAPHICS, "graphics", "fsr_version", "auto", 1, "FSR version",
      "FSR 4.1 runs on a Radeon RX 6000 or newer with a recent driver, FSR 3.1 on the others. 3.1 asks less of the graphics "
      "card.", LIST(k_fsrv, k_fsrv_n) },
    { OPT_GRAPHICS, "graphics", "sharpening", "high", 0, "FSR sharpening",
      "The sharpening pass of FSR. Only with one of the FSR scalings.", LIST(k_level, k_level_n) },
    { OPT_GRAPHICS, "graphics", "cas", "off", 0, "CAS sharpening",
      "AMD's contrast adaptive sharpening, for bilinear and sharp bilinear scaling: crisper detail, edges not overdone.",
      LIST(k_level, k_level_n) },
    { OPT_GRAPHICS, "graphics", "antialiasing", "off", 0, "Anti-aliasing",
      "Smooths jagged edges after a frame is drawn. Costs next to nothing.", LIST(k_aa, k_aa_n) },
    { OPT_GRAPHICS, "graphics", "anisotropy", "game", 0, "Anisotropic filtering",
      "Sharper textures seen at an angle.", LIST(k_aniso, k_aniso_n) },
    { OPT_GRAPHICS, "graphics", "vibrance", "off", 0, "Colour vibrance",
      "Livelier colours: the dull ones raised the most, strong ones far less.", LIST(k_level, k_level_n) },
    { OPT_GRAPHICS, "graphics", "contrast", "off", 0, "Contrast",
      "Lit surfaces and highlights stand out more; deep shadows keep their detail.", LIST(k_level, k_level_n) },
    { OPT_GRAPHICS, "graphics", "deband", "off", 0, "Debanding",
      "Smooths the steps in dark gradients, fog and skies, with a fine grain.", SWITCH },

    { OPT_DISPLAY, "display", "mode", "windowed", 0, "Window",
      "Borderless covers the whole screen. F11 switches it too.", LIST(k_mode, k_mode_n) },
    { OPT_DISPLAY, "display", "window_size", "1280x720", 1, "Window size",
      "In windowed mode. The window can also be dragged to any size.", LIST(k_size, k_size_n) },
    { OPT_DISPLAY, "display", "ultrawide", "off", 1, "Ultrawide",
      "On a screen or window wider than 16:9 the scene fills it. Menus and movies stay in the middle.", SWITCH },
    { OPT_DISPLAY, "display", "vsync", "on", 0, "VSync",
      "Wait for the display's refresh: no tearing.", SWITCH },
    { OPT_DISPLAY, "display", "show_fps", "title", 0, "Frame rate display",
      "On screen: a small counter in the top right corner, with a line that shows late frames.", LIST(k_fps, k_fps_n) },
    { OPT_DISPLAY, "display", "shader_hint", "on", 0, "Shader build indicator",
      "A spinner in the bottom left corner while new shaders are built.", SWITCH },

    { OPT_CONTROLS, "input", "device", "auto", 1, "Device",
      "Which devices play the games. With the first, either one does at any time.", LIST(k_dev, k_dev_n) },
    { OPT_CONTROLS, "input", "button_icons", "auto", 0, "Button pictures",
      "In the games: those of the controller or keyboard last used, or always the same.",
      LIST(k_icons, k_icons_n) },
    { OPT_CONTROLS, "input", "vibration", "on", 0, "Vibration", "Controller rumble.", SWITCH },
    { OPT_CONTROLS, "input", "deadzone", "0.24", 0, "Stick dead zone",
      "How far a stick moves before it counts.", LIST(k_dz, k_dz_n) },
    { OPT_CONTROLS, "input", "enter_button", "cross", 1, "Confirm button",
      "The button that confirms in the system's own questions and in this menu.", LIST(k_enter, k_enter_n) },

    { OPT_SYSTEM, "system", "menu_language", "auto", 0, "Menu language", "The language of this menu.",
      LIST(k_uilang, k_uilang_n) },
    { OPT_SYSTEM, "system", "language", "auto", 1, "Game language",
      "Text and speech of the games. This disc has English, French and Spanish.", LIST(k_lang, k_lang_n) },
    { OPT_SYSTEM, "system", "mute_background", "off", 0, "Mute in the background",
      "No sound while another program's window is in front. The game runs on.", SWITCH },
    { OPT_SYSTEM, "trophies", "notices", "on", 0, "Trophy notices",
      "A notice over the game when a trophy is earned. Without it they are earned all the same.", SWITCH },

    { OPT_CHEATS, "cheats", "damage_taken", "1", 0, "Damage Kratos takes",
      "None is infinite health. Deep falls and some scripted ends still kill.", LIST(k_taken, k_taken_n) },
    { OPT_CHEATS, "cheats", "damage_dealt", "1", 0, "Damage Kratos deals",
      "To enemies. With one hit, bosses take 5x, so that their fights run in order.", LIST(k_dealt, k_dealt_n) },
    { OPT_CHEATS, "cheats", "orbs_gain", "1", 0, "Red orbs picked up",
      "Each red orb that comes in counts for more.", LIST(k_gain, k_gain_n) },
    { OPT_CHEATS, "cheats", "max_orbs", "off", 0, "Always 999,999 red orbs",
      "Buy every upgrade. The orbs stay in the save once the game is saved.", SWITCH },
    { OPT_CHEATS, "cheats", "infinite_magic", "off", 0, "Infinite magic",
      "Spells cost nothing. Kratos has to have one first.", SWITCH },
    { OPT_CHEATS, "cheats", "infinite_fire", "off", 0, "Infinite Thera's Bane",
      "Ghost of Sparta: the fire of the blades does not run out.", SWITCH },
    { OPT_CHEATS, "cheats", "auto_qte", "off", 0, "Auto QTE",
      "Quick time events answer themselves. You still press the button that starts a finisher.", LIST(k_qte, k_qte_n) },

    { OPT_MODS, "mods", "use", "on", 0, "Texture mods",
      "Your pictures and HD packs for the games' textures. In a game, close the menu to see it.", SWITCH },

    { OPT_LAUNCHER, "launcher", "after", "return", 0, "After the game", "What the launcher does once a game is closed.",
      LIST(k_after, k_after_n) },
};

int origins_option_count(void) { return (int)(sizeof k_options / sizeof k_options[0]); }
const Option* origins_option(int i) { return &k_options[i]; }

int origins_option_value(const Option& o)
{
    if (!o.names) return ps3_settings_bool(o.section, o.key, NULL, !strcmp(o.def, "on"));
    const char* v = ps3_settings_str(o.section, o.key, NULL, o.def);
    for (int i = 0; i < o.n; i++)
        if (ps3_settings_ieq(o.values[i], v)) return i;
    char *end, *e;
    const double d = strtod(v, &end);
    if (end != v && !*end)   /* 0.240 for 0.24 */
        for (int i = 0; i < o.n; i++)
            if (fabs(strtod(o.values[i], &e) - d) < 1e-6 && e != o.values[i] && !*e) return i;
    return -1;
}

int origins_option_applies(const Option& o)
{
    const int version = !strcmp(o.key, "fsr_version");
    if (!version && strcmp(o.key, "antialiasing")) return 1;
    return ps3_settings_ieq(ps3_settings_str("graphics", "scaling", NULL, "bilinear"), "fsr3") ? version : !version;
}

const char* origins_option_name(const Option& o, int value) { return o.names ? o.names[value] : value ? "On" : "Off"; }

const char* origins_option_tab(int tab)
{
    static const char* const names[OPT_TABS] = { "Graphics", "Display", "Controls", "System", "Cheats", "Trophies" };
    return names[tab];
}

static const Key k_keys[] = {
    { "lstick_up", "Left stick up", "W" },        { "lstick_down", "Left stick down", "S" },
    { "lstick_left", "Left stick left", "A" },    { "lstick_right", "Left stick right", "D" },
    { "rstick_up", "Right stick up", "Up" },      { "rstick_down", "Right stick down", "Down" },
    { "rstick_left", "Right stick left", "Left" }, { "rstick_right", "Right stick right", "Right" },
    { "up", "D-pad up", "1" },                    { "right", "D-pad right", "2" },
    { "down", "D-pad down", "3" },                { "left", "D-pad left", "4" },
    { "cross", "Cross", "Space" },                { "circle", "Circle", "L, F" },
    { "square", "Square", "J, MouseLeft" },       { "triangle", "Triangle", "K, MouseRight" },
    { "l1", "L1", "LShift" },                     { "r1", "R1", "E" },
    { "l2", "L2", "Q" },                          { "r2", "R2", "R" },
    { "l3", "L3", "C" },                          { "r3", "R3", "V" },
    { "start", "Start", "Enter" },                { "select", "Select", "Tab" },
};

int origins_key_count(void) { return (int)(sizeof k_keys / sizeof k_keys[0]); }
const Key* origins_key(int i) { return &k_keys[i]; }
