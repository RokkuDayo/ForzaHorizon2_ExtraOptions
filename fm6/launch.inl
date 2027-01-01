#include "shared/locales/motorsport.h"
/* AssistOptions has its own descriptor list. Share Video's OFF/ON choices. */
static Property launch_props[3];
static Link launch_links[3];
static void **assist_get(unsigned index, void **out, Property *p, void *page) {
    (void)p;
    (void)page;
    int value = values[index];
    return ((void **(*)(void **, int *))(image + 0x255f30))(out, &value);
}
static void assist_set(unsigned index, Property *p, void *page, Byte *box) {
    int value = read_index(box, 1);
    if (value < 0 || values[index] == value) return;
    values[index] = value;
    save_settings(assist_settings);
    ((void (*)(void *, Property *))(image + 0x2e200c))(page, p);
}
static void **launch_get(void **o, Property *p, void *page) {
    return assist_get(LAUNCH, o, p, page);
}
static void launch_set(Property *p, void *page, Byte *box) {
    assist_set(LAUNCH, p, page, box);
}
static void **auto_get(void **o, Property *p, void *page) {
    return assist_get(AUTO_SETTING, o, p, page);
}
static void auto_set(Property *p, void *page, Byte *box) {
    assist_set(AUTO_SETTING, p, page, box);
}
static int register_launch(void) {
    static int ready;
    if (ready) return 1;
    Byte *owner = image + 0x1d687b0;
    Link **list = (Link **)(owner + 0x40);
    if (!memory_is_writable(list, 8) || !*list || !make_choices(1)) return 0;
    typedef void *(*Ctor)(Property *, void *, const char *, void *, void *, void *, void *);
    Link *head = *list;
    for (unsigned i = 0; i < 3; i++) {
        Property *p = launch_props + i;
        void *type = ((void *(*)(int))(image + (i == 1 ? 0x3fef68 : 0x401ae8)))(0);
        void *get = i == 1 ? get_V_SWITCHES : i == 2 ? auto_get : launch_get;
        void *set = i == 1 ? NULL : i == 2 ? auto_set : launch_set;
        ((Ctor)(image + 0x2e19cc))(p, owner,
                                   i == 1   ? "EoLaunchChoices"
                                   : i == 2 ? "EoAutodriveMode"
                                            : "EoLaunchControl",
                                   type, NULL, get, set);
        if (p->vtable != image + 0x1998728 || p->owner != owner || p->type != type || p->getter != get ||
            p->setter != set)
            return 0;
        launch_links[i] = (Link){p, head};
        head = launch_links + i;
    }
    *list = head;
    ready = 1;
    return 1;
}
static int assist_layout(char *out, size_t len, const char *src, size_t used) {
    static const char trigger[] =
        "<EventTrigger RoutedEvent=\"Keyboard.GotKeyboardFocus\" SourceName=\"EoLaunch\">"
        "<BeginStoryboard><Storyboard><StringAnimationUsingKeyFrames Storyboard.TargetName=\"TextBlock_FocusedDescription\" Storyboard.TargetProperty=\"Text\">"
        "<DiscreteStringKeyFrame KeyTime=\"0\" Value=\"" EO_LAUNCH_HELP "\"/>"
        "</StringAnimationUsingKeyFrames></Storyboard></BeginStoryboard></EventTrigger>"
        "<EventTrigger RoutedEvent=\"Keyboard.GotKeyboardFocus\" SourceName=\"EoAutodrive\">"
        "<BeginStoryboard><Storyboard><StringAnimationUsingKeyFrames Storyboard.TargetName=\"TextBlock_FocusedDescription\" Storyboard.TargetProperty=\"Text\">"
        "<DiscreteStringKeyFrame KeyTime=\"0\" Value=\"" EO_AUTODRIVE_HELP "\"/>"
        "</StringAnimationUsingKeyFrames></Storyboard></BeginStoryboard></EventTrigger>";
    static const char row[] =
        "<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\">"
        "<local:SpinnerControl x:Name=\"EoLaunch\" Label=\"@EO:launch@\" ItemsSource=\"{Binding EoLaunchChoices}\" "
        "SelectedIndex=\"{Binding EoLaunchControl, Mode=TwoWay}\"/></ContentControl>"
        "<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\">"
        "<local:SpinnerControl x:Name=\"EoAutodrive\" Label=\"@EO:autodrive@\" ItemsSource=\"{Binding EoLaunchChoices}\" "
        "SelectedIndex=\"{Binding EoAutodriveMode, Mode=TwoWay}\"/></ContentControl>";
    const char *end = text_find_unique(src, used, "</Page.Triggers>");
    const char *bonus = text_find_unique(src, used, "<Control x:Name=\"Control_TotalBonus\"");
    if (!end || !bonus || end >= bonus || text_find(src, used, "EoLaunchControl") ||
        used + sizeof(trigger) + sizeof(row) - 2 > len)
        return 0;
    memory_copy(out, src, end - src);
    out += end - src;
    memory_copy(out, trigger, sizeof(trigger) - 1);
    out += sizeof(trigger) - 1;
    memory_copy(out, end, bonus - end);
    out += bonus - end;
    memory_copy(out, row, sizeof(row) - 1);
    out += sizeof(row) - 1;
    memory_copy(out, bonus, src + used - bonus);
    out += src + used - bonus;
    size_t size = used + sizeof(trigger) + sizeof(row) - 2;
    return localize_page(out - size, size, len, fm6_localized_text());
}
