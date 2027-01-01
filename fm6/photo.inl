/* Photo Mode owns the override only until the scene closes. */
static Property photo_props[5];
static Link photo_links[5];
static int photo_ready;
static struct {
    Byte *page, *proxy, *actual;
    Byte visible;
} hidden_driver;

static Byte *photo_ptr(Byte *base, unsigned offset) {
    void *p = NULL;
    return base && memory_read_pointer(base + offset, &p) ? p : NULL;
}
static Byte *photo_car(Byte *page) {
    Byte *camera = photo_ptr(page, 0x1010);
    if (photo_ptr(camera, 0) != image + 0x19e3bc8) return NULL;
    Byte *target = photo_ptr(camera, 0x10);
    for (int i = 0; target && i < 3; i++, target = photo_ptr(target, 8)) {
        if (photo_ptr(target, 0) != image + 0x1963ac0 || photo_ptr(target - 32, 0) != image + 0x1962010)
            continue;
        Byte *proxy = photo_ptr(target - 32, 0x4e00);
        Byte *vt = photo_ptr(proxy, 0);
        if ((vt == image + 0x1a051a8 || vt == image + 0x1a03950) &&
            photo_ptr(vt, 0x3e0) == image + 0x25bf3c &&
            photo_ptr(photo_ptr(photo_ptr(proxy, 8), 0), 0x3e0) == image + 0x839ea0)
            return target - 32;
    }
    return NULL;
}
static Byte *photo_proxy(Byte *page) {
    return photo_ptr(photo_car(page), 0x4e00);
}
#include "fm6/parts.inl"
static void draw_driver(Byte *proxy, Byte visible) {
    ((void (*)(void *, Byte))(image + 0x25bf3c))(proxy, visible);
}
static void restore_driver(void) {
    Byte *proxy = hidden_driver.proxy;
    if (!proxy) return;
    if (photo_ptr(proxy, 8) == hidden_driver.actual &&
        (photo_ptr(proxy, 0) == image + 0x1a051a8 || photo_proxy(hidden_driver.page) == proxy))
        draw_driver(proxy, hidden_driver.visible);
    if (photo_ptr(proxy, 0) == image + 0x1a051a8) ((void (*)(void *))(image + 0x553024))(proxy);
    hidden_driver.page = hidden_driver.proxy = hidden_driver.actual = NULL;
}
static void photo_close(Byte *page) {
    grid_selection = 0;
    if (parts.page == page) parts_end();
    if (hidden_driver.page == page) restore_driver();
    ((void (*)(void *))(image + 0xbe51c4))(page);
}
static void **photo_get(void **out, Property *p, Byte *page) {
    *out = NULL;
    if (p == photo_props + 2 || p == photo_props + 4)
        return ((void **(*)(void **, void *))(image + 0x178a60))(out,
                                                                 collections[p == photo_props + 4 ? 6 : 4]);
    int n = p == photo_props + 3 ? grid_selection
            : p == photo_props   ? page == hidden_driver.page
                                 : *(unsigned *)(page + 0x200) != 0x8f;
    return ((void **(*)(void **, int *))(image + 0x255f30))(out, &n);
}
static void photo_set(Property *p, Byte *page, Byte *box) {
    if (p == photo_props + 3) {
        int value = read_index(box, GRID_VARIANTS);
        if (value >= 0 && value != grid_selection) {
            grid_selection = value;
            ((void (*)(void *, Property *))(image + 0x2e200c))(page, p);
        }
        return;
    }
    int n = read_index(box, 1);
    if (n < 0 || n == (page == hidden_driver.page)) return;
    restore_driver();
    if (n) {
        Byte *proxy = photo_proxy(page), *actual = photo_ptr(proxy, 8);
        if (actual && memory_read(actual + 0x575, &hidden_driver.visible, 1)) {
            if (photo_ptr(proxy, 0) == image + 0x1a051a8) ((void (*)(void *))(image + 0x8500d0))(proxy);
            hidden_driver.page = page;
            hidden_driver.proxy = proxy;
            hidden_driver.actual = actual;
            draw_driver(proxy, 0);
        } else
            log_append("FM6: unavailable Photo Mode driver target.\r\n");
    }
    page[0x10bd] = 1;
    ((void (*)(void *, Property *))(image + 0x2e200c))(page, p);
}
static int register_photo(void) {
    if (photo_ready) return 1;
    static const char *const keys[] = {"EoPhotoDriver", "EoPhotoAvailable", "EoPhotoDriverChoices",
                                       "PhotoGrid", "PhotoGridChoices"};
    static void *const sets[] = {photo_set, NULL, NULL, photo_set, NULL};
    Byte *owner = image + 0x1d6b230;
    Link **list = (Link **)(owner + 0x40);
    if (!memory_is_writable(list, 8) || !make_choices(4) || !make_choices(6)) return 0;
    void *integer = ((void *(*)(int))(image + 0x401ae8))(0);
    void *collection = ((void *(*)(int))(image + 0x3fef68))(0);
    Link *head = *list;
    typedef void *(*Ctor)(Property *, void *, const char *, void *, void *, void *, void *);
    for (unsigned i = 0; i < ARRAY_COUNT(photo_props); ++i) {
        Property *p = photo_props + i;
        void *type = i == 2 || i == 4 ? collection : integer;
        ((Ctor)(image + 0x2e19cc))(p, owner, keys[i], type, NULL, (void *)photo_get, sets[i]);
        if (p->vtable != image + 0x1998728 || p->owner != owner || p->type != type ||
            p->getter != (void *)photo_get || p->setter != sets[i])
            return 0;
        photo_links[i] = (Link){p, head};
        head = photo_links + i;
    }
    void *boolean = ((void *(*)(int))(image + 0x4140e4))(0);
    for (unsigned i = 0; i < ARRAY_COUNT(part_props); ++i) {
        Property *p = part_props + i;
        ((Ctor)(image + 0x2e19cc))(p, owner, part_names[i], boolean, NULL, (void *)part_get, NULL);
        if (p->owner != owner || p->type != boolean || p->getter != (void *)part_get) return 0;
        part_links[i] = (Link){p, head};
        head = part_links + i;
    }
    *list = head;
    photo_ready = 1;
    return 1;
}

#include "shared/motorsport_grid_style.inl"
static int driver_layout(char *src, size_t len, char *dst, size_t used) {
    static const char title[] = "{local:Loc InGame.IDs_Photo_Label_Presets}";
    static const char binding[] = "{TemplateBinding Label}";
    static const char label[] = "Label=\"{local:Loc InGame.IDs_Photo_Label_Presets}\" ";
    static const char row[] =
        "<local:SpinnerControl Label=\"@EO:driver@\" Margin=\"0,0,0,2\" "
        "ItemsSource=\"{Binding EoPhotoDriverChoices}\" SelectedIndex=\"{Binding EoPhotoDriver, Mode=TwoWay}\">"
        "<local:SpinnerControl.Style><Style TargetType=\"{x:Type local:SpinnerControl}\" BasedOn=\"{StaticResource PictureModeSpinnerControl}\">"
        "<Style.Triggers><DataTrigger Binding=\"{Binding EoPhotoAvailable}\" Value=\"0\">"
        "<Setter Property=\"Visibility\" Value=\"Collapsed\"/></DataTrigger></Style.Triggers></Style>"
        "</local:SpinnerControl.Style></local:SpinnerControl>";
    static const char grid_start[] = "<local:SpinnerControl Margin=\"0,0,0,2\" Label=\"";
    static const char grid_end[] =
        "\" Style=\"{StaticResource EoCompositionSpinner}\" ItemsSource=\"{Binding PhotoGridChoices}\" SelectedIndex=\"{Binding PhotoGrid, Mode=TwoWay}\"/>";
    const char *caption = fm6_localized_text()->grid->title;
    char title_utf8[384];
    if (localized_upper_utf8(caption, title_utf8, sizeof(title_utf8))) caption = title_utf8;
    size_t title_len = 0;
    while (caption[title_len])
        ++title_len;
    const char *focus = text_find_unique(dst, used, "<Canvas x:Name=\"Canvas_FocusBrackets\"");
    const char *effects = text_find_unique(dst, used, "<Grid x:Name=\"Grid_CameraEffects\"");
    const char *a = text_find_unique(dst, used, title);
    const char *b = text_find_unique(dst, used, "ItemsSource=\"{Binding Presets}\"");
    const char *c = b ? text_find(b, dst + used - b, "</StackPanel>") : NULL;
    if (!a || !c || a + sizeof(title) - 1 > b || used + sizeof(row) + sizeof(label) > len) return 0;
    const char *group = text_find_unique(dst, used, "<VisualStateGroup x:Name=\"VisualStateGroup\">");
    const char *footer = text_find_unique(dst, used, "<local:ControllerButtonPanel x:Name=\"HelpPanel\"");
    const char *back = text_find_unique(dst, used, "<local:ControllerButtonControl x:Name=\"ButtonBack\"");
    const char *actions = back ? text_find(back, dst + used - back, "</local:ControllerButtonPanel>") : NULL;
    if (!actions) return 0;
    actions += sizeof("</local:ControllerButtonPanel>") - 1;
    const char *layer = text_find_unique(dst, used, "<Grid x:Name=\"Grid_Footer\"");
    if (!focus || !effects || !group || focus < group || effects < focus || effects > b || group < a ||
        group > b || !footer || !back || !layer || layer < c || footer < layer || back < footer ||
        used + sizeof(grid_start) + sizeof(grid_end) + title_len + sizeof(grid_overlay) + sizeof(grid_gate) +
                9 + sizeof(row) + sizeof(label) + sizeof(part_states) + sizeof(parts_overlay) +
                sizeof(part_prompt) + sizeof(part_footer) + sizeof(part_actions) + sizeof(damage_prompt) >
            len)
        return 0;
    char *out = src;
    memory_copy(out, dst, a - dst);
    out += a - dst;
    memory_copy(out, binding, sizeof(binding) - 1);
    out += sizeof(binding) - 1;
    a += sizeof(title) - 1;
    memory_copy(out, a, group - a);
    out += group - a;
    memory_copy(out, part_states, sizeof(part_states) - 1);
    out += sizeof(part_states) - 1;
    memory_copy(out, group, focus - group);
    out += focus - group;
    memory_copy(out, grid_overlay, sizeof(grid_overlay) - 1);
    out += sizeof(grid_overlay) - 1;
    memory_copy(out, grid_gate, sizeof(grid_gate) - 1);
    out += sizeof(grid_gate) - 1;
    memory_copy(out, focus, effects - focus);
    out += effects - focus;
    memory_copy(out, "</Canvas>", 9);
    out += 9;
    memory_copy(out, effects, b - effects);
    out += b - effects;
    memory_copy(out, label, sizeof(label) - 1);
    out += sizeof(label) - 1;
    memory_copy(out, b, c - b);
    out += c - b;
    memory_copy(out, row, sizeof(row) - 1);
    out += sizeof(row) - 1;
    memory_copy(out, grid_start, sizeof(grid_start) - 1);
    out += sizeof(grid_start) - 1;
    memory_copy(out, caption, title_len);
    out += title_len;
    memory_copy(out, grid_end, sizeof(grid_end) - 1);
    out += sizeof(grid_end) - 1;
    memory_copy(out, c, layer - c);
    out += layer - c;
    memory_copy(out, parts_overlay, sizeof(parts_overlay) - 1);
    out += sizeof(parts_overlay) - 1;
    memory_copy(out, layer, footer - layer);
    out += footer - layer;
    memory_copy(out, part_footer, sizeof(part_footer) - 1);
    out += sizeof(part_footer) - 1;
    memory_copy(out, footer, back - footer);
    out += back - footer;
    memory_copy(out, part_prompt, sizeof(part_prompt) - 1);
    out += sizeof(part_prompt) - 1;
    const char *end_panel = actions - (sizeof("</local:ControllerButtonPanel>") - 1);
    memory_copy(out, back, end_panel - back);
    out += end_panel - back;
    memory_copy(out, damage_prompt, sizeof(damage_prompt) - 1);
    out += sizeof(damage_prompt) - 1;
    memory_copy(out, end_panel, actions - end_panel);
    out += actions - end_panel;
    memory_copy(out, part_actions, sizeof(part_actions) - 1);
    out += sizeof(part_actions) - 1;
    memory_copy(out, actions, dst + used - actions);
    out += dst + used - actions;
    size_t final = add_grid_style(src, out - src, len, "<Style x:Key=\"PictureModeSpinnerControl\"", 20);
    if (!final) return 0;
    return localize_page(src, final, len, fm6_localized_text());
}
