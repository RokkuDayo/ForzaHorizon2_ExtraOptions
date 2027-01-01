#include "shared/locales/motorsport.h"
#include "fm6/audio_buses.h"

static const UiLabel audio_labels[AUDIO_COUNT]={
    UI_volume_music,
    UI_volume_voiceover,
    UI_volume_car,
    UI_volume_other_cars,
    UI_volume_tyres,
    UI_volume_collision,
    UI_volume_chassis,
    UI_volume_track_ambience,
    UI_volume_crowd,
    UI_volume_environment_reverb,
    UI_volume_rain_on_car,
    UI_volume_interface_sounds,
    UI_volume_forzavista_effects,
};
static Property audio_props[AUDIO_COUNT];
static Link audio_links[AUDIO_COUNT];
static int audio_registered;
static LONG audio_saved[AUDIO_COUNT];

static float audio_scale(float gain,const uint64_t *key) {
    for (unsigned j=0;j<ARRAY_COUNT(buses);++j) {
        if (key[0]==buses[j].guid[0] && key[1]==buses[j].guid[1])
            return gain*(values[AUDIO_FIRST+buses[j].index]*.01f);
    }
    return gain;
}

// Apply after FMOD's automation and VCA gain. The bus remains in RSI until
// the native epilogue. Bus +0x70 returns the description at +0xb0 (7c9b50).
static int audio_gain(Byte *bus,float gain) {
    Byte *desc=*(Byte **)(bus+0xb0);
    if (audio_enabled && desc) {
        uint64_t id[2];
        const uint64_t *key=((const uint64_t *(*)(void *,void *))(*(void ***)desc)[5])(desc,id);
        if (key) gain=audio_scale(gain,key);
    }
    return ((int (*)(void *,float))(image+0x65e870))(*(void **)(bus+0x118),gain);
}

// Refresh existing groups on the studio thread only when a slider changes.
// New groups pass through audio_gain as part of normal setup.
static int audio_update(Byte *system) {
    static LONG applied;
    int result=((int (*)(void *))(image+0x7bf650))(system);
    LONG revision=audio_revision;
    if (!result && audio_enabled && revision!=applied) {
        for (unsigned j=0;j<ARRAY_COUNT(buses);++j) {
            Byte *bus=((Byte *(*)(void *,const void *,int))(image+0x789be0))(
                system+0x148,buses[j].guid,-1);
            if (bus && *(void **)(bus+0x118)) ((int (*)(void *))(image+0x7c78f0))(bus);
        }
        applied=revision;
    }
    return result;
}

static void audio_change(unsigned i,int n,void *page) {
    if (values[AUDIO_FIRST+i]==n) return;
    audio_enabled=1;
    values[AUDIO_FIRST+i]=n;
    InterlockedIncrement(&audio_revision);
    if (page && audio_registered)
        ((void (*)(void *,void *))(image+0x2e200c))(page,audio_props+i);
}
static void audio_init(void *page) {
    for (unsigned i=0;i<AUDIO_COUNT;++i) audio_saved[i]=values[AUDIO_FIRST+i];
    ((void (*)(void *))(image+0xb5732c))(page);
}
static Byte audio_accept(void *self,void *arg) {
    Byte accepted=((Byte (*)(void *,void *))(image+0xb6adbc))(self,arg);
    if (accepted && active) save_settings(audio_settings);
    return accepted;
}
static Byte audio_cancel(void *self,void *arg) {
    for (unsigned i=0;i<AUDIO_COUNT;++i) audio_change(i,audio_saved[i],NULL);
    return ((Byte (*)(void *,void *))(image+0xb6b284))(self,arg);
}
static Byte audio_reset(void *self,void *arg) {
    void *page=((void **)self)[1];
    for (unsigned i=0;i<AUDIO_COUNT;++i) audio_change(i,100,page);
    return ((Byte (*)(void *,void *))(image+0xb6b348))(self,arg);
}
static void **audio_get(void **out,unsigned i) {
    float v=values[AUDIO_FIRST+i]*.01f;
    *out=NULL;
    ((void **(*)(void **,const float *))(image+0x255414))(out,&v);
    return out;
}
static void audio_set(unsigned i,void *page,Byte *boxed) {
    float v;
    if (boxed && memory_read(boxed+0x28,&v,4) && float_is_finite(v) && v>=0 && v<=1)
        audio_change(i,(int)(v*100+.5f),page);
}
#define AUDIO_BIND(i) \
static void **ag##i(void **out,Property *p,void *page) { (void)p;(void)page;return audio_get(out,i); } \
static void as##i(Property *p,void *page,Byte *box) { (void)p;audio_set(i,page,box); }
AUDIO_BIND(0) AUDIO_BIND(1) AUDIO_BIND(2) AUDIO_BIND(3) AUDIO_BIND(4)
AUDIO_BIND(5) AUDIO_BIND(6) AUDIO_BIND(7) AUDIO_BIND(8) AUDIO_BIND(9)
AUDIO_BIND(10) AUDIO_BIND(11) AUDIO_BIND(12)
#undef AUDIO_BIND
static const char *const audio_names[]={"Ea0","Ea1","Ea2","Ea3","Ea4","Ea5","Ea6","Ea7","Ea8","Ea9","Ea10","Ea11","Ea12"};
static int register_audio(void) {
    if (audio_registered) return 1;
    static void *const get[]={ag0,ag1,ag2,ag3,ag4,ag5,ag6,ag7,ag8,ag9,ag10,ag11,ag12};
    static void *const set[]={as0,as1,as2,as3,as4,as5,as6,as7,as8,as9,as10,as11,as12};
    _Static_assert(ARRAY_COUNT(get)==AUDIO_COUNT && ARRAY_COUNT(set)==AUDIO_COUNT &&
                   ARRAY_COUNT(audio_names)==AUDIO_COUNT,"audio bindings");
    Property volume;
    Link **list=(Link **)(image+0x1d68ec0);
    if (!memory_read(image+0x1dc8190,&volume,sizeof(volume)) ||
        volume.vtable!=image+0x1998728 || volume.owner!=image+0x1d68e80 ||
        volume.type!=image+0x1d967b0 || !memory_is_writable(list,8) || !*list) return 0;
    typedef void *(*Ctor)(Property *,void *,const char *,void *,void *,void *,void *);
    Link *head=*list;
    for (unsigned i=0;i<AUDIO_COUNT;++i) {
        Property *p=audio_props+i;
        ((Ctor)(image+0x2e19cc))(p,volume.owner,audio_names[i],volume.type,NULL,get[i],set[i]);
        if (p->vtable!=volume.vtable || p->owner!=volume.owner || p->getter!=get[i] || p->setter!=set[i]) return 0;
        audio_links[i]=(Link){p,head};
        head=audio_links+i;
    }
    *list=head;
    audio_registered=1;
    return 1;
}

// Share one row template and reuse the native track and focus brushes.
static int audio_layout(char *src,size_t len,char *dst,size_t used) {
    const char *track=text_find_unique(dst,used,"<Track x:Name=\"PART_Track\"");
    const char *tail=text_find_unique(dst,used,"</Track>");
    const char *resources=text_find_unique(dst,used,"</Page.Resources>");
    const char *category=text_find_unique(dst,used,"<Grid x:Name=\"Grid_HeaderCategory\"");
    const char *desc=text_find_unique(dst,used,"<TextBlock x:Name=\"TextBlock_FocusedDescription\"");
    if (!track || !tail || !resources || !category || !desc || track>=tail ||
        tail>=resources || resources>=category || category>=desc ||
        text_find(dst,used,"Ea0")) return 0;
    const char *end=text_find(desc,used-(desc-dst),"/>");
    if (!end) return 0;
    end+=2;
    size_t n=0;
#define SPAN(a,b) do { size_t k_=(b); if (k_>len-n) return 0; memory_copy(src+n,(a),k_);n+=k_; } while(0)
#define PUT(a) SPAN(a,text_length(a))
    SPAN(dst,resources-dst);
    PUT("<Style x:Key=\"EA\" TargetType=\"{x:Type Slider}\" BasedOn=\"{StaticResource AudioAdjustSliderStyle}\">"
        "<Setter Property=\"Height\" Value=\"34\"/><Setter Property=\"Margin\" Value=\"0\"/><Setter Property=\"Maximum\" Value=\"1\"/>"
        "<Setter Property=\"Template\"><Setter.Value><ControlTemplate TargetType=\"{x:Type Slider}\">"
        "<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\"><Grid><Grid.ColumnDefinitions>"
        "<ColumnDefinition Width=\"*\"/><ColumnDefinition Width=\"*\" MaxWidth=\"{StaticResource SpinnerOptionsMaxWidth}\"/></Grid.ColumnDefinitions>"
        "<ContentControl Content=\"{TemplateBinding Tag}\" Tag=\"{TemplateBinding IsFocused}\" Style=\"{StaticResource OptionsCategoryNameControlStyle}\"/>"
        "<Track Grid.Column=\"1\" ");
    SPAN(track+7,tail+8-(track+7));
    PUT("<TextBlock Grid.Column=\"1\" HorizontalAlignment=\"Center\" Margin=\"350,0,0,0\" Tag=\"{TemplateBinding IsFocused}\" "
        "Text=\"{Binding Value, RelativeSource={RelativeSource TemplatedParent}, ConverterParameter=fracpercentage, Converter={StaticResource AudioOptionsNumUnitConverter}}\" "
        "Style=\"{StaticResource OptionNameTextBlockStyle}\"/></Grid></ContentControl>"
        "<ControlTemplate.Triggers><Trigger Property=\"IsFocused\" Value=\"True\">"
        "<Setter TargetName=\"Decrease\" Property=\"Background\" Value=\"{StaticResource ForzaFocusBrush}\"/>"
        "<Setter TargetName=\"Thumb\" Property=\"Background\" Value=\"{StaticResource ForzaFocusAmbientBrush}\"/>"
        "</Trigger></ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter></Style>");
    SPAN(resources,category-resources);
    const LocalizedText *text = fm6_localized_text();
    PUT("<StackPanel x:Name=\"EaRows\">");
    for (unsigned i=0;i<AUDIO_COUNT;++i) {
        char caption[128];
        if (!localized_upper_utf8(text->ui[audio_labels[i]], caption, sizeof(caption))) return 0;
        PUT("<Slider Style=\"{StaticResource EA}\" Tag=\"");PUT(caption);
        PUT("\" Value=\"{Binding ");PUT(audio_names[i]);PUT(", Mode=TwoWay}\"/>");
    }
    PUT("</StackPanel>");
    // Leave enough room for Subtitles above the footer at 1080p.
    const char *gap=text_find(category,desc-category,"Margin=\"0,34,0,0\"");
    if (!gap) return 0;
    SPAN(category,gap-category);
    PUT("Margin=\"0,16,0,0\"");
    gap+=sizeof("Margin=\"0,34,0,0\"")-1;
    SPAN(gap,desc-gap);
    PUT("<Grid><Grid.Style><Style TargetType=\"{x:Type Grid}\"><Style.Triggers>"
        "<DataTrigger Binding=\"{Binding IsKeyboardFocusWithin, ElementName=EaRows}\" Value=\"True\">"
        "<Setter Property=\"Visibility\" Value=\"Collapsed\"/></DataTrigger></Style.Triggers></Style></Grid.Style>");
    SPAN(desc,end-desc);
    PUT("</Grid><TextBlock Text=\"@eo:volumeHelp@\">"
        "<TextBlock.Style><Style TargetType=\"{x:Type TextBlock}\" BasedOn=\"{StaticResource OptionsDescriptionTextBlockStyle}\">"
        "<Style.Triggers><DataTrigger Binding=\"{Binding IsKeyboardFocusWithin, ElementName=EaRows}\" Value=\"False\">"
        "<Setter Property=\"Visibility\" Value=\"Collapsed\"/></DataTrigger></Style.Triggers></Style></TextBlock.Style></TextBlock>");
    SPAN(end,dst+used-end);
#undef PUT
#undef SPAN
    return localize_page(src, n, len, text);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_test_channel(unsigned i,int accept) {
    if (accept && active) save_settings(audio_settings);
    return i<AUDIO_COUNT?values[AUDIO_FIRST+i]:-1;
}
__declspec(dllexport) float fm6_test_gain(const uint64_t *key,float gain) {
    return audio_scale(gain,key);
}
__declspec(dllexport) void fm6_test_volume(unsigned i,float v) {
    Byte box[0x30]={0};
    memory_copy(box+0x28,&v,4);
    if (i<AUDIO_COUNT) audio_set(i,NULL,box);
}
#endif
