#ifndef ORIGINS_OPTIONS_H
#define ORIGINS_OPTIONS_H
/* The settings a player can change, in one table (options.cpp): where origins-r.ini has each, its values and its texts. */

enum { OPT_GRAPHICS, OPT_DISPLAY, OPT_CONTROLS, OPT_SYSTEM, OPT_CHEATS, OPT_TROPHIES, OPT_TABS,
       OPT_LAUNCHER = OPT_TABS /* in the launcher alone, on its System page */,
       OPT_MODS /* the launcher's Mods page; in a game the last of Graphics */ };

struct Option {
    int tab;
    const char *section, *key, *def;   /* def is what the runtime does without the setting */
    int next_start;                    /* read once, when a game starts */
    const char *label, *desc;          /* English; T() gives the translation */
    const char* const* values;
    const char* const* names;          /* NULL: a switch, off and on */
    int n;
};

int origins_option_count(void);
const Option* origins_option(int i);
const char* origins_option_tab(int tab);
/* Which of the option's values the settings have now, -1 for one that is not among them. */
int origins_option_value(const Option& o);
/* 0 for one that does nothing beside the others: FSR's version without FSR 3.1 / 4.1, the anti-aliasing with it. */
int origins_option_applies(const Option& o);
/* A value's name in English: "On", "Off", or the option's own. */
const char* origins_option_name(const Option& o, int value);

/* The keyboard: [keyboard]'s keys, as cellPad reads them, with this port's layout. */
struct Key { const char *key, *label, *def; };
int origins_key_count(void);
const Key* origins_key(int i);

#endif
