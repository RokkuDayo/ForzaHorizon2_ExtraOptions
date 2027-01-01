/* Native HudOptions float properties. The page owns neither the descriptors
   nor the list nodes. Both must survive page destruction and reopening. */
typedef struct {
    void *vtable;
    Byte header[32];
    void *getter,*setter,*unused;
    const char *name;
    void *type,*owner;
    uint64_t flags;
} Property;
_Static_assert(sizeof(Property)==0x60,"FM6 descriptor layout");
typedef struct Link { Property *property; struct Link *next; } Link;
#include "fm6/video.inl"
#include "fm6/launch.inl"
#include "fm6/manufacturer.inl"
#include "fm6/favorites.inl"
enum { HUD_MODE=5, HUD_CHOICES=12, HUD_RECOMMENDED=13, HUD_BOOLEAN=14, HUD_CINEMA=15, HUD_POWER=16, HUD_SPRING=17, HUD_POWER_LIST=18, HUD_SPRING_LIST=19, HUD_COUNT=20 };
static Property props[HUD_COUNT];
static Link links[HUD_COUNT];
static int registered;
static SRWLOCK page_lock;
// Use the Audio page column widths and focus styling for both HUD sections.
static const char style[]="<Style x:Key=\"EoFovSliderStyle\" TargetType=\"{x:Type Slider}\"><Setter Property=\"local:Audio.PlayFocusSound\" Value=\"True\"/><Setter Property=\"Focusable\" Value=\"True\"/><Setter Property=\"Margin\" Value=\"0\"/><Setter Property=\"Height\" Value=\"34\"/><Setter Property=\"Maximum\" Value=\"" FOV_STRING(FOV_MAX) "\"/><Setter Property=\"SmallChange\" Value=\"0.5\"/><Setter Property=\"LargeChange\" Value=\"0\"/><Setter Property=\"Template\"><Setter.Value><ControlTemplate TargetType=\"{x:Type Slider}\">"
    "<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\"><Grid><Grid.ColumnDefinitions>"
    "<ColumnDefinition Width=\"*\"/><ColumnDefinition Width=\"*\" MaxWidth=\"{StaticResource SpinnerOptionsMaxWidth}\"/></Grid.ColumnDefinitions>"
    "<ContentControl Content=\"{TemplateBinding Tag}\" Tag=\"{TemplateBinding IsFocused}\" Style=\"{StaticResource OptionsCategoryNameControlStyle}\"/>"
    "<Track Grid.Column=\"1\" x:Name=\"PART_Track\" Margin=\"15,0,0,0\" Width=\"355\" Height=\"2\" HorizontalAlignment=\"Left\"><Track.DecreaseRepeatButton><RepeatButton x:Name=\"Decrease\" Style=\"{StaticResource OptionsDecreaseSliderButtonStyle}\"/></Track.DecreaseRepeatButton><Track.Thumb><Thumb x:Name=\"Thumb\" Style=\"{StaticResource OptionsAdjustSliderThumbStyle}\"/></Track.Thumb><Track.IncreaseRepeatButton><RepeatButton x:Name=\"Increase\" Style=\"{StaticResource OptionsIncreaseSliderButtonStyle}\"/></Track.IncreaseRepeatButton></Track>"
    "<TextBlock Grid.Column=\"1\" HorizontalAlignment=\"Center\" Margin=\"350,0,0,0\" Tag=\"{TemplateBinding IsFocused}\" "
    "Text=\"{Binding Value, RelativeSource={RelativeSource TemplatedParent}}\" Style=\"{StaticResource OptionNameTextBlockStyle}\"/>"
    "</Grid></ContentControl>"
    "<ControlTemplate.Triggers><Trigger Property=\"IsFocused\" Value=\"True\"><Setter TargetName=\"Decrease\" Property=\"Background\" Value=\"{StaticResource ForzaFocusBrush}\"/><Setter TargetName=\"Thumb\" Property=\"Background\" Value=\"{StaticResource ForzaFocusAmbientBrush}\"/></Trigger></ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter></Style>";
static const char *names[]={"EoFovDriver","EoFovHood","EoFovBumper","EoFovChase","EoFovFarChase",
    "EoDriftMode","EoCS","EoCV","EoCR","EoDS","EoDV","EoDR","EoDriftChoices","EoRecommendedCars","EoRecommendedChoices","EoAutodriveCinematic","EoPowerUnits","EoSpringUnits","EoPowerChoices","EoSpringChoices"};

// Map stored settings to slider steps without changing the underlying INI value.
static int hud_step(unsigned i,int stored) {
    static const int stock_half[]={100,132,100,100,116};
    return stored ? stored : stock_half[i];
}
static void **hud_get(void **out,unsigned i,void *page) {
    (void)page;
    *out=NULL;
    if(i>=HUD_POWER_LIST)return ((void **(*)(void **,void *))(image+0x178a60))(out,collections[7+i-HUD_POWER_LIST]);
    if(i>=HUD_POWER){
        int choice=values[POWER_UNITS+i-HUD_POWER];
        return ((void **(*)(void **,int *))(image+0x255f30))(out,&choice);
    }
    if (i==HUD_CHOICES || i==HUD_BOOLEAN)
        return ((void **(*)(void **,void *))(image+0x178a60))(out,collections[i==HUD_BOOLEAN?1:2]);
    if (i==HUD_MODE || i==HUD_RECOMMENDED || i==HUD_CINEMA) {
        int mode=values[i==HUD_CINEMA?CINEMA_SETTING:i==HUD_RECOMMENDED?RECOMMENDED:DRIFT_FIRST];
        return ((void **(*)(void **,int *))(image+0x255f30))(out,&mode);
    }
    float value=i<HUD_MODE ? hud_step(i,values[i])*.5f : (float)values[DRIFT_FIRST+i-HUD_MODE];
    ((void **(*)(void **,const float *))(image+0x255414))(out,&value);
    return out;
}
static void hud_set(unsigned i,Property *property,void *page,Byte *boxed) {
    if(i==HUD_POWER || i==HUD_SPRING){
        unsigned key=POWER_UNITS+i-HUD_POWER;
        int choice=read_index(boxed,3);
        if(choice<0 || values[key]==choice)return;
        values[key]=choice;
        refresh_units();
        if(page)((void (*)(void *,void *))(image+0x2e200c))(page,property);
        return;
    }
    unsigned index=i==HUD_CINEMA ? CINEMA_SETTING : i==HUD_RECOMMENDED ? RECOMMENDED : i<HUD_MODE ? i : DRIFT_FIRST+i-HUD_MODE;
    int step;
    if (i==HUD_MODE || i==HUD_RECOMMENDED || i==HUD_CINEMA) {
        step=read_index(boxed,i==HUD_MODE?2:1);
        if (step<0) return;
    } else {
        float v;
        if (!boxed || !memory_read(boxed+0x28,&v,4) || !float_is_finite(v)) return;
        if (i<HUD_MODE) {
            if (v<FOV_MIN || v>FOV_MAX) return;
            step=(int)(v*2+.5f);
            if (hud_step(i,values[i])==step) return;
        } else {
            if (v<0 || v>100) return;
            step=(int)(v+.5f);
        }
    }
    if (values[index]==step) return;
    values[index]=step;
    if (page) ((void (*)(void *,void *))(image+0x2e200c))(page,property);
}
/* Native binding may supply a different descriptor pointer. Keep the
   channel identity independent of the argument, as in the original hooks. */
#define HUD_BIND(i) static void **get##i(void **out,Property *p,void *page) { \
    (void)p; return hud_get(out,i,page); } \
    static void set##i(Property *p,void *page,Byte *boxed) { hud_set(i,p,page,boxed); }
HUD_BIND(0) HUD_BIND(1) HUD_BIND(2) HUD_BIND(3) HUD_BIND(4) HUD_BIND(5)
HUD_BIND(6) HUD_BIND(7) HUD_BIND(8) HUD_BIND(9) HUD_BIND(10) HUD_BIND(11) HUD_BIND(13) HUD_BIND(15)
HUD_BIND(16) HUD_BIND(17)
#undef HUD_BIND
static void **get18(void **out,Property *p,void *page){(void)p;return hud_get(out,HUD_POWER_LIST,page);}
static void **get19(void **out,Property *p,void *page){(void)p;return hud_get(out,HUD_SPRING_LIST,page);}
static void **get12(void **out,Property *p,void *page) {
    (void)p; return hud_get(out,HUD_CHOICES,page);
}
static void **get14(void **out,Property *p,void *page) {
    (void)p; return hud_get(out,HUD_BOOLEAN,page);
}
static void *getters[]={get0,get1,get2,get3,get4,get5,get6,get7,get8,get9,get10,get11,get12,get13,get14,get15,get16,get17,get18,get19};
static void *setters[]={set0,set1,set2,set3,set4,set5,set6,set7,set8,set9,set10,set11,NULL,set13,NULL,set15,set16,set17,NULL,NULL};
static int register_hud(void) {
    if (registered) return 1;
    Property camera,volume;
    Link **list=(Link **)(image+0x1d6ac20);
    if (!memory_read(image+0x1dccf60,&camera,sizeof(camera)) ||
        !memory_read(image+0x1dc8190,&volume,sizeof(volume)) ||
        camera.vtable!=image+0x1998728 || volume.vtable!=camera.vtable ||
        camera.owner!=image+0x1d6abe0 || volume.type!=image+0x1d967b0 ||
        !memory_is_writable(list,8) || !*list) return 0;
    typedef void *(*Ctor)(Property *,void *,const char *,void *,void *,void *,void *);
    Link *head=*list;
    if (!make_choices(1) || !make_choices(2) || !make_choices(7) || !make_choices(8)) return 0;
    void *integer=((void *(*)(int))(image+0x401ae8))(0);
    void *collection=((void *(*)(int))(image+0x3fef68))(0);
    for (unsigned i=0;i<HUD_COUNT;++i) {
        void *type=(i==HUD_MODE || i==HUD_RECOMMENDED || i==HUD_CINEMA || i==HUD_POWER || i==HUD_SPRING)?integer:(i==HUD_CHOICES || i==HUD_BOOLEAN || i>=HUD_POWER_LIST)?collection:volume.type;
        Property *p=props+i;
        ((Ctor)(image+0x2e19cc))(p,camera.owner,names[i],type,NULL,getters[i],setters[i]);
        if (p->vtable!=camera.vtable || p->owner!=camera.owner || p->type!=type ||
            p->getter!=getters[i] || p->setter!=setters[i]) return 0;
        links[i]=(Link){p,head};
        head=links+i;
    }
    *list=head;
    registered=1;
    return 1;
}

static int space(char c) { return c==' ' || c=='\r' || c=='\n' || c=='\t'; }

#include "fm6/audio.inl"
/* Hide UI uses FullScreenMode. Keep the independent save states intact. */
#include "fm6/photo.inl"
static int photo_layout(char *src,size_t len) {
    const char *state=text_find_unique(src,len,"<VisualState x:Name=\"FullScreenMode\">");
    const char *end=state ? text_find(state,src+len-state,"</VisualState>") : NULL;
    const char *logo=end ? text_find_unique(state,end-state,"Storyboard.TargetName=\"Image_WatermarkLogo\"") : NULL;
    const char *stop=logo ? text_find(logo,end-logo,"</ObjectAnimationUsingKeyFrames>") : NULL;
    const char *key=stop ? text_find_unique(logo,stop-logo,"Visibility.Visible}\"") : NULL;
    if (!key) return 0;
    /* Pad outside the attribute to preserve the resource length. */
    memory_copy(src+(key-src),"Visibility.Hidden}\" ",sizeof("Visibility.Hidden}\" ")-1);
    return 1;
}
static unsigned wheel_template(const char *src,size_t len) {
    if (text_find(src,len,"ForzaUI.Scenes.F532_UpgradePartSelect")) return 1;
    if (text_find(src,len,"ForzaUI.F552_EverymanPartSelect")) return 2;
    return 0;
}
static int layout(char *src,size_t len,char *dst) {
    if (text_find(src,len<128?len:128,"ForzaUI.F730_PhotoMode") && !photo_layout(src,len)) return 0;
    size_t used=0;
    char quote=0;
    int tag=0;
    for (size_t i=0;i<len;) {
        char c=src[i];
        if (!quote && !tag && len-i>=4 && memory_equal(src+i,"<!--",4)) {
            const char *end=text_find(src+i+4,len-i-4,"-->");
            if (!end) return 0;
            i=end-src+3;
            continue;
        }
        if (!quote && space(c)) {
            size_t j=i+1;
            while (j<len && space(src[j])) ++j;
            if (j==len && !tag) break;
            if (tag || (used && dst[used-1]=='>' && j<len && src[j]=='<')) {
                if (tag) dst[used++]=' ';
                i=j;
                continue;
            }
        }
        if (quote) { if (c==quote) quote=0; }
        else if (tag && (c=='"' || c=='\'')) quote=c;
        else if (c=='<') tag=1;
        else if (c=='>') tag=0;
        dst[used++]=c;
        ++i;
    }
    if (text_find(dst,used,"ForzaUI.Scenes.WPF.AssistOptions")) return assist_layout(src,len,dst,used);
    if (text_find(dst,used,"ForzaUI.Scenes.F111_ModelSelect")) return favorite_layout(src,len,dst,&used,3);
    if (text_find(dst,used,"ForzaUI.F113_CarSortFilter")) return favorite_layout(src,len,dst,&used,2);
    if (text_find(dst,used,"<DataTemplate x:Key=\"ModelItemTemplate\"")) return favorite_layout(src,len,dst,&used,1);
    if (wheel_template(dst,used)) return make_layout(src,len,dst,used);
    if (text_find(dst,used,"ForzaUI.F730_PhotoMode")) return driver_layout(src,len,dst,used);
    if (text_find(dst,used,"ForzaUI.F865_AudioOptions")) return audio_layout(src,len,dst,used);
    if (text_find(dst,used,"ForzaUI.F866_VideoOptions")) return video_layout(src,len,dst,used);
    if (text_find(dst,used,"x:Class=\"ForzaUI.Scenes.WPF.Pause\"")) {
        const char *hud=text_find_unique(dst,used,"<Button x:Name=\"Button_HUD\"");
        static const char tab[]="<Button x:Name=\"EoVideo\" Content=\"@EO:video@\" "
            "Style=\"{StaticResource HorizontalMenuButtonStyle}\" "
            "Visibility=\"{Binding Visibility, ElementName=Button_HUD}\"/>";
        size_t n=sizeof(tab)-1;
        if (!hud || used+n>len || text_find(dst,used,"EoVideo")) return 0;
        size_t before=hud-dst;
        memory_copy(src,dst,before);
        memory_copy(src+before,tab,n);
        memory_copy(src+before+n,hud,used-before);
        return localize_page(src, used + n, len, fm6_localized_text());
    }
    const char *resources=text_find_unique(dst,used,"<Page.Resources>");
    const char *damage=text_find_unique(dst,used,"<ContentControl x:Name=\"Control_Damage\"");
    const char *first=text_find_unique(dst,used,"<ContentControl x:Name=\"Control_Camera\"");
    const char *end=damage ? text_find(damage,used-(damage-dst),"</StackPanel>") : NULL;
    if (!resources || !first || !end || resources>=first || first>=damage) return 0;
    size_t a=resources-dst+sizeof("<Page.Resources>")-1;
    size_t offset=0;
#define ADD_N(p,n) do { size_t size_=(n); if (size_>len-offset) return 0; \
    memory_copy(src+offset,(p),size_); offset+=size_; } while (0)
#define ADD(p) ADD_N(p,text_length(p))
    const char *units=text_find_unique(first,end-first,"<ContentControl x:Name=\"Control_Units\"");
    const LocalizedText *unit_text = fm6_localized_text();
    char cinema[512], recommended[512], drift[512];
    if (!localized_upper_utf8(unit_text->settings_names[5], cinema, sizeof(cinema)) ||
        !localized_upper_utf8(unit_text->recommended_cars, recommended, sizeof(recommended)) ||
        !localized_upper_utf8(unit_text->camera, drift, sizeof(drift))) return 0;
    ADD_N(dst,a);
    ADD(style);
    const char *header=text_find_unique(dst,used,"<Grid x:Name=\"Grid_ListHeader\"");
    if (!header || header<dst+a || header>=first) return 0;
    const char *triggers=text_find_unique(dst,used,"</Page.Triggers>");
    if(triggers && triggers>=dst+a && triggers<header){
        ADD_N(dst+a,triggers-(dst+a));
        ADD("<EventTrigger RoutedEvent=\"Keyboard.GotKeyboardFocus\" SourceName=\"EoAutodriveCinematic\"><BeginStoryboard><Storyboard>"
            "<StringAnimationUsingKeyFrames Storyboard.TargetName=\"TextBlock_FocusedDescription\" Storyboard.TargetProperty=\"(TextBlock.Text)\">"
            "<DiscreteStringKeyFrame KeyTime=\"0\" Value=\"Use cinematic cameras during Autodrive.\"/>"
            "</StringAnimationUsingKeyFrames></Storyboard></BeginStoryboard></EventTrigger>");
        ADD("<EventTrigger RoutedEvent=\"Keyboard.GotKeyboardFocus\" SourceName=\"EoRecommendedCars\"><BeginStoryboard><Storyboard>"
            "<StringAnimationUsingKeyFrames Storyboard.TargetName=\"TextBlock_FocusedDescription\" Storyboard.TargetProperty=\"(TextBlock.Text)\">"
            "<DiscreteStringKeyFrame KeyTime=\"0\" Value=\"Show recommended cars first in Buy Cars. They also appear under their manufacturers.\"/>"
            "</StringAnimationUsingKeyFrames></Storyboard></BeginStoryboard></EventTrigger>");
        for(unsigned i=0;units && i<2;i++){
            ADD("<EventTrigger RoutedEvent=\"Keyboard.GotKeyboardFocus\" SourceName=\"");ADD(names[HUD_POWER+i]);
            ADD("\"><BeginStoryboard><Storyboard><StringAnimationUsingKeyFrames Storyboard.TargetName=\"TextBlock_FocusedDescription\" Storyboard.TargetProperty=\"(TextBlock.Text)\"><DiscreteStringKeyFrame KeyTime=\"0\" Value=\"");
            ADD(unit_text->unit_descriptions[i]);
            ADD("\"/></StringAnimationUsingKeyFrames></Storyboard></BeginStoryboard></EventTrigger>");
        }
        a=triggers-dst;
    }
    ADD_N(dst+a,header-(dst+a));
    // Keep both headers in the scrolling content so the final HUD rows remain reachable.
    ADD("<ScrollViewer Height=\"680\" Focusable=\"False\" CanContentScroll=\"True\" ClipToBounds=\"True\" VerticalScrollBarVisibility=\"Auto\" HorizontalScrollBarVisibility=\"Disabled\"><StackPanel>");
    for (unsigned i=0;i<HUD_CHOICES;++i) {
        if (i==0 || i==HUD_MODE) {
            if (i==HUD_MODE) ADD("<Grid Height=\"34\"/>");
            ADD("<Grid Height=\"32\"><Grid.ColumnDefinitions><ColumnDefinition Width=\"1*\"/><ColumnDefinition Width=\"1*\" MaxWidth=\"{StaticResource SpinnerOptionsMaxWidth}\"/></Grid.ColumnDefinitions>"
                "<TextBlock Text=\""); ADD(i==HUD_MODE ? drift : "@EO:fieldOfView@"); ADD("\" Style=\"{StaticResource OptionsHeaderTextBlockStyle}\"/>"
                "<TextBlock Grid.Column=\"1\" Text=\"{local:Loc MyProfile.IDS_MusicVolume_Option_Low}\" Style=\"{StaticResource OptionsHeaderTextBlockStyle}\"/>"
                "<TextBlock Grid.Column=\"1\" Text=\"{local:Loc MyProfile.IDS_MusicVolume_Option_High}\" Style=\"{StaticResource OptionsHeaderTextBlockStyle}\" HorizontalAlignment=\"Right\" Margin=\"15,0,67,0\"/></Grid>");
        }
        if (i==HUD_MODE) continue;
        ADD("<Slider Style=\"{StaticResource EoFovSliderStyle}\" Tag=\"");  
        char caption[512];
        const char *view = i < HUD_MODE ? unit_text->fov_views[(i + 2) % 5]
                          : i < 9 ? unit_text->fov_views[0] : unit_text->ui[UI_cockpit];
        if (!localized_upper_utf8(view, caption, sizeof(caption))) return 0;
        ADD(caption);
        if (i > HUD_MODE) {
            if (!localized_upper_utf8(unit_text->parameters[(i - 6) % 3], caption, sizeof(caption))) return 0;
            ADD(" ");
            ADD(caption);
        }
        ADD("\" x:Name=\""); ADD(names[i]); ADD("\" Value=\"{Binding "); ADD(names[i]); ADD(", Mode=TwoWay}\"");
        if (i<HUD_MODE) ADD(" Minimum=\"" FOV_STRING(FOV_MIN) "\"");
        else ADD(" SmallChange=\"1\"");
        ADD("/>");
    }
    ADD("<Grid Height=\"34\"/>");
    ADD_N(header,first-header);
    ADD("<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\"><local:SpinnerControl x:Name=\"EoDriftMode\" Label=\"@EO:driftMode@\" SelectedIndex=\"{Binding EoDriftMode, Mode=TwoWay}\" ItemsSource=\"{Binding EoDriftChoices}\"/></ContentControl>");
    ADD("<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\"><local:SpinnerControl x:Name=\"EoAutodriveCinematic\" Label=\""); ADD(cinema); ADD("\" SelectedIndex=\"{Binding EoAutodriveCinematic, Mode=TwoWay}\" ItemsSource=\"{Binding EoRecommendedChoices}\"/></ContentControl>");
    ADD("<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\"><local:SpinnerControl x:Name=\"EoRecommendedCars\" Label=\""); ADD(recommended); ADD("\" SelectedIndex=\"{Binding EoRecommendedCars, Mode=TwoWay}\" ItemsSource=\"{Binding EoRecommendedChoices}\"/></ContentControl>");
    if(!units){ADD_N(first,end-first);}else{
        const char *after=units?text_find(units,end-units,"</ContentControl>"):NULL;
        if(!after)return 0;
        after+=sizeof("</ContentControl>")-1;
        ADD_N(first,after-first);
        for(unsigned i=0;i<2;i++){
            char label[512];
            if (!localized_upper_utf8(unit_text->unit_names[i], label, sizeof(label))) return 0;
            ADD("<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\" Visibility=\"{Binding UnitsVisibility}\"><local:SpinnerControl x:Name=\"");
            ADD(names[HUD_POWER+i]);ADD("\" Label=\"");ADD(label);
            ADD("\" SelectedIndex=\"{Binding ");ADD(names[HUD_POWER+i]);
            ADD(", Mode=TwoWay}\" ItemsSource=\"{Binding ");ADD(names[HUD_POWER_LIST+i]);
            ADD("}\" IsLocked=\"{Binding UnitsIsLocked}\"/></ContentControl>");
        }
        ADD_N(after,end-after);
    }
    ADD("</StackPanel></ScrollViewer>");
    ADD_N(end,dst+used-end);
#undef ADD
#undef ADD_N
    return localize_page(src, offset, len, unit_text);
}
#include "fm6/home_assists.inl"
static void inspect(Byte *obj,void **out) {
    struct { char *data; int length,capacity; } res;
    char prefix[128];
    if (!memory_read(obj+0x28,&res,sizeof(res)) || !res.data ||
        res.length<1024 || res.length>196608 ||
        !memory_read(res.data,prefix,sizeof(prefix))) return;
    /* Stock class attribute starts at byte 27. Avoid scanning unrelated assets. */
    int home=text_find(prefix,sizeof(prefix),"ForzaUI.Scenes.WPF.F100_MainHomeMenu")!=NULL;
    int drivers=fm6_driver_count && text_find(prefix,sizeof(prefix),"ForzaUI.F806_DriverSelect");
    int assist=text_find(prefix,sizeof(prefix),"ForzaUI.Scenes.WPF.AssistOptions")!=NULL;
    int video=text_find(prefix,sizeof(prefix),"ForzaUI.F866_VideoOptions")!=NULL;
    int pause=text_find(prefix,sizeof(prefix),"x:Class=\"ForzaUI.Scenes.WPF.Pause\"")!=NULL;
    int audio=text_find(prefix,sizeof(prefix),"ForzaUI.F865_AudioOptions")!=NULL;
    int photo=text_find(prefix,sizeof(prefix),"ForzaUI.F730_PhotoMode")!=NULL;
    unsigned wheels=wheel_template(prefix,sizeof(prefix));
    int makes=wheels || text_find(prefix,sizeof(prefix),"ForzaUI.Scenes.F111_ModelSelect");
    int favorites=favorites_enabled() && (text_find(prefix,sizeof(prefix),"ForzaUI.F113_CarSortFilter") ||
        (text_find(prefix,sizeof(prefix),"<ResourceDictionary") &&
         memory_is_writable(res.data,res.length) && text_find(res.data,res.length,"<DataTemplate x:Key=\"ModelItemTemplate\"")));
    if (!home && !drivers && !favorites && !assist && !makes && !photo && !audio && !pause && !video && !text_find(prefix,sizeof(prefix),"x:Class=\"ForzaUI.Scenes.WPF.HudOptions\"")) return;
    AcquireSRWLockExclusive(&page_lock);
    /* The extended Video XAML exceeds the stock buffer. Return a native
       TArray<char> to this reader and leave the cached resource intact. */
    if(drivers || home){
        size_t cap=res.length+(home?6144:fm6_driver_count*5120+256);
        char *buf=HeapAlloc(GetProcessHeap(),0,cap+res.length);
        size_t size=buf && memory_read(res.data,buf+cap,res.length)?
            (home?home_layout:picker_layout)(buf,cap,buf+cap,res.length):0;
        Byte *array=NULL;
        if(size && *(void **)obj==image+0x1a15d50)
            ((Byte **(*)(Byte **,int))(image+0x176c8c))(&array,(int)size);
        if(array && *(char **)(array+0x28)){
            memory_copy(*(char **)(array+0x28),buf,size);
            *out=array;
            release_ui(obj);
            if(drivers)driver_menu_ready=1;
            else log_append("FM6: installed Options Assists tile.\r\n");
        }else if(array)release_ui(array);
        if(buf)HeapFree(GetProcessHeap(),0,buf);
        ReleaseSRWLockExclusive(&page_lock);
        return;
    }
    size_t len=res.length+(photo?sizeof(grid_overlay)+20480:wheels?32768:video?3072:0);
    char *copy=HeapAlloc(GetProcessHeap(),0,len*2);
    if (copy && memory_read(res.data,copy,res.length) && (!text_find(copy,res.length,assist?"EoLaunchControl":favorites?"EoFavorite":makes?(wheels?"EoMakePanel":favorites_enabled()?"EoFavoriteLegend":"EoShowRecommendations"):photo?"EoPhotoDriver":audio?"EaRows":pause?"EoVideo":video?"EoBrightness":"EoFovDriver"))) {
        if (video || wheels || photo) {
            for (size_t i=res.length;i<len;++i) copy[i]=' ';
            Byte *array=NULL;
            if (*(void **)obj==image+0x1a15d50 && layout(copy,len,copy+len) && (photo?register_photo():wheels?register_makes(wheels):register_video()))
                ((Byte **(*)(Byte **,int))(image+0x176c8c))(&array,(int)len);
            if (array && *(char **)(array+0x28)) {
                memory_copy(*(char **)(array+0x28),copy,len);
                *out=array;
                release_ui(obj);
                log_append(photo?"FM6: installed Photo Mode grids.\r\n":wheels?"FM6: installed wheel grid.\r\n":"FM6: installed Video and livery settings.\r\n");
            } else {
                if (array) release_ui(array);
                log_append(photo?"FM6: keeping native Photo Mode resource.\r\n":wheels?"FM6: keeping native parts page.\r\n":"FM6: keeping native Video resource.\r\n");
            }
        } else if (layout(copy,len,copy+len) && memory_is_writable(res.data,len) && (pause || favorites || (assist ? register_launch() : makes ? (register_recommendations() && (!favorites_enabled() || register_favorite()) && ((!make_key && !make_pad) || register_makes(0))) : audio ? register_audio() : register_hud()))) {
            memory_copy(res.data,copy,len);
            log_append(favorites ? "FM6: installed favorites layout.\r\n" : assist ? "FM6: installed Launch Control assist.\r\n" : makes ? "FM6: installed manufacturer grid.\r\n" : audio ? "FM6: installed Audio sliders.\r\n" : pause ? "FM6: installed pause Video tab.\r\n" : "FM6: installed HUD FOV and drift camera controls.\r\n");
        } else log_append("FM6: UI layout or descriptors incompatible. Keeping original resource.\r\n");
    }
    if (copy) HeapFree(GetProcessHeap(),0,copy);
    ReleaseSRWLockExclusive(&page_lock);
}
static void **resource_get(Byte *reader,void **out) {
    Byte *obj=*(Byte **)(reader+0x38);
    *out=obj;
    if (obj) {
        ++*(unsigned *)(obj+0x10);
        inspect(obj,out);
    }
    return out;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) size_t Fm6TestGrid(char *src,size_t len,char *out,size_t cap){
    size_t n=len+sizeof(grid_overlay)+20480;
    if(n*2>cap)return 0;
    memory_copy(out,src,len);
    for(size_t i=len;i<n;i++)out[i]=' ';
    return layout(out,n,out+n)?n:0;
}
#endif
