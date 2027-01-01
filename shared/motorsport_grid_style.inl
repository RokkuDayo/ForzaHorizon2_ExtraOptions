// Reuse the title's spinner and focus animations. Only the grid needs a
// narrower value column and a common vertical center for text and arrows.
static size_t add_grid_style(char *xml, size_t n, size_t cap, const char *base, int inset) {
    const char *start = text_find_unique(xml, n, base);
    if (!start) return 0;
    const char *body = text_find(start, xml + n - start, " TargetType=");
    const char *fit = body ? text_find(body, xml + n - body, "<Viewbox x:Name=\"Viewbox_FitText\"") : NULL;
    const char *arrows =
        fit ? text_find(fit, xml + n - fit, "<StackPanel x:Name=\"StackPanel_Arrows\"") : NULL;
    const char *tail = arrows ? text_find(arrows, xml + n - arrows, " UseLayoutRounding=") : NULL;
    const char *tmpl = tail ? text_find(tail, xml + n - tail, "</ControlTemplate>") : NULL;
    const char *end = tmpl ? text_find(tmpl, xml + n - tmpl, "</Style>") : NULL;
    if (!end) return 0;
    end += sizeof("</Style>") - 1;
    static const char key[] = "<Style x:Key=\"EoCompositionSpinner\"";
    static const char value[] = "<Viewbox x:Name=\"Viewbox_FitText\" Grid.Row=\"1\" Margin=\"";
    static const char content[] =
        ",0,12,8\" HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" StretchDirection=\"DownOnly\">"
        "<TextBlock x:Name=\"PART_Text\" Margin=\"0\" TextAlignment=\"Left\" Text=\"{Binding SelectedItem, RelativeSource={RelativeSource TemplatedParent}}\" "
        "Style=\"{StaticResource InfoPanelItemInfoLightTextBlockStyle}\" TextWrapping=\"NoWrap\"/></Viewbox>"
        "<StackPanel x:Name=\"StackPanel_Arrows\" Grid.Column=\"1\" Grid.Row=\"1\" Margin=\"0,0,15,8\" "
        "HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\"";
    size_t extra =
        sizeof(key) - 1 + (fit - body) + sizeof(value) - 1 + 2 + sizeof(content) - 1 + (end - tail);
    if (n + extra >= cap) return 0;
    for (size_t i = n; i > (size_t)(end - xml); --i)
        xml[i - 1 + extra] = xml[i - 1];
    char *out = xml + (end - xml);
    memory_copy(out, key, sizeof(key) - 1);
    out += sizeof(key) - 1;
    memory_copy(out, body, fit - body);
    out += fit - body;
    memory_copy(out, value, sizeof(value) - 1);
    out += sizeof(value) - 1;
    memory_copy(out, inset == 15 ? "15" : "20", 2);
    out += 2;
    memory_copy(out, content, sizeof(content) - 1);
    out += sizeof(content) - 1;
    memory_copy(out, tail, end - tail);
    xml[n + extra] = 0;
    return n + extra;
}
