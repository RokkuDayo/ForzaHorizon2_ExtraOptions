#ifndef FH2_LOGGING_H
#define FH2_LOGGING_H
#include "shared/extra_options.h"

// Literal sections can be written together with the first message.
#define EO_LOG_SECTION(title) "\r\n==================== " title " ====================\r\n"
#define EO_LOG_RULE "============================================================\r\n"

int log_title_start(const wchar_t *directory, const wchar_t *name, const char *title);
void log_title_settings(const wchar_t *ini);
void log_fh2ff_settings(const wchar_t *ini);
void log_reset(void);
void log_set_named(const wchar_t *directory, const wchar_t *name);
void log_set_directory(const wchar_t *directory);
void log_append(const char *message);
void log_append_value(const char *label, int value);
void log_start(const wchar_t *directory, const ModOptions *options);
#endif
