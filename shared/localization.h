#ifndef EO_LOCALIZATION_H
#define EO_LOCALIZATION_H
#include <stddef.h>

enum { GRID_VARIANTS = 36 };

typedef struct {
    const char *title;
    const wchar_t *labels[GRID_VARIANTS];
} GridText;

typedef struct {
    const char *nitrous, *nitrous_description, *refill, *refill_description;
} NitrousText;

typedef enum {
#define EO_LABEL(key) UI_##key,
#include "locales/keys.def"
#undef EO_LABEL
    UI_COUNT
} UiLabel;

typedef struct {
    const char *ui[UI_COUNT];
    const wchar_t *quickshot, *badgeDescription, *garageConfirm, *driveEnabled;
    const wchar_t *timeLabel, *weatherLabel, *weather[7];
    const char *badgeName, *badgeHelp;
    const GridText *grid;
    NitrousText nitrous_options;
    const char *control_switches[2];
    const char *camera, *driver;
    const wchar_t *photo_lights, *photo_custom_time, *photo_hour;
    const char *player_character, *player_character_description;
    const char *recommended_cars, *recommended_cars_description;
    const char *open_world_drivatars, *open_world_drivatars_description;
    const char *fov_label;
    const char *master_volume;
    const char *skill_point_notification, *skill_point_description;
    const char *skill_counter_shake, *skill_counter_shake_description;
    const char *speed_zone_vignette, *speed_zone_vignette_description;
    const char *vignette_effect, *vignette_effect_description;
    const char *unit_names[2], *unit_descriptions[2];
    const wchar_t *garage_label, *garage_question;
    const char *parameters[3];
    const char *descriptions[4];
    const wchar_t *choices[3];
    const char *fov_views[5];
    const char *fov_description;
    const wchar_t *open_world_only;
    const char *motion_label, *motion_description;
    const wchar_t *motion_choices[3];
    const char *settings_names[21];
    const char *settings_descriptions[21];
    const wchar_t *default_choice;
    const wchar_t *minimap_choices[2];
    const wchar_t *spawn_choices[2];
    const wchar_t *car_position_choices[2];
    const wchar_t *division_label;
    const wchar_t *event_labels[4];
    const wchar_t *grid_choices[3];
    const wchar_t *manufacturer_jump, *recommended_jump;
    const wchar_t *favorite_add, *favorite_remove, *favorites, *favorite_legend;
    const wchar_t *value_sort;
    const wchar_t *sort_jump[6]; // Class, year, value, pack, captured, division
} LocalizedText;

const LocalizedText *fh2_localized_text(unsigned char *game_image);
const LocalizedText *localized_text_from_tables(const void *tables);
/* Language-only lookup for other title profiles; never reads FH2 memory. */
const LocalizedText *localized_text_for_code(const char *code);
const wchar_t *localized_upper(const wchar_t *text, wchar_t *buffer, int capacity);
int localized_upper_utf8(const char *text, char *buffer, int capacity);
size_t localize_markup(char *xml, size_t length, size_t capacity, const LocalizedText *text);
int localize_page(char *xml, size_t length, size_t capacity, const LocalizedText *text);
#endif
