#ifndef ORIGINS_OPTIONS_H
#define ORIGINS_OPTIONS_H
/* The settings a player can change, in one table (options.cpp): where origins-r.ini has each, its values and its texts. */

enum { OPT_GRAPHICS, OPT_DISPLAY, OPT_CONTROLS, OPT_SYSTEM, OPT_TROPHIES, OPT_TABS };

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

#endif
