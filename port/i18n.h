#ifndef ORIGINS_I18N_H
#define ORIGINS_I18N_H
/* The port's own languages. A text is looked up by its English, as gettext does: T() for UTF-8, TW() for UTF-16. Without
 * a translation, or with English chosen, the English comes back. */

/* system.menu_language: "auto" (Windows' display language), "en" or a translation ("id"). */
void i18n_set(const char* code);
/* The language shown: "en" or a translation's code. */
const char* i18n_code(void);
/* The translation of Windows' display language, or "en". */
const char* i18n_windows_language(void);

const char* T(const char* en);
const wchar_t* TW(const wchar_t* en);

#endif
