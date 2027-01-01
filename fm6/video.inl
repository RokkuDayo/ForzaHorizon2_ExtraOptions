/* FM6 Monument VideoOptions. Keep descriptors and list sources alive across
   page instances, as the binding engine holds raw descriptor pointers. */
#include "shared/motorsport_samples.h"
#include "shared/localization.h"
static const LocalizedText *fm6_localized_text(void){
    LONG lang=fm6_profile_language();
    return localized_text_for_code((const char *)&lang);
}
enum { V_BLUR, V_COCKPIT, V_CAL, V_4K, V_SAMPLES, V_SPEEDS, V_SWITCHES, V_QUALITY, V_SAMPLE_CHOICES, V_COUNT };
static Property video_props[V_COUNT];
static Link video_links[V_COUNT];
#include "shared/photo_grid_ui.inl"
static void *collections[9];
static int video_ready,calibration;
static LONG saved_blur,saved_cockpit,saved_4k,saved_samples;
static const int speeds[]={50,100,200};
static int speed_index(int n) { return n<75 ? 0 : n<=150 ? 1 : 2; }

static void release_ui(void *p) {
    if (p && !--*(unsigned *)((Byte *)p+0x10))
        ((void (*)(void *))(image+0x11ad8c))(p);
}
static void notify_video(void *page,unsigned i) {
    ((void (*)(void *,Property *))(image+0x2e200c))(page,video_props+i);
}
static void **video_get(void **out,unsigned i) {
    *out=NULL;
    if (i>=V_SPEEDS)
        return ((void **(*)(void **,void *))(image+0x178a60))(out,collections[i==V_SAMPLE_CHOICES?5:i==V_QUALITY?3:i-V_SPEEDS]);
    int n=i==V_SAMPLES ? values[PHOTO_PRESET] : i==V_CAL ? calibration : i==V_BLUR ? speed_index(values[BLUR]) :
          i==V_COCKPIT ? values[COCKPIT] : values[LIVERY_4K];
    return ((void **(*)(void **,int *))(image+0x255f30))(out,&n);
}
#define VIDEO_GETTER(id) static void **get_##id(void **out,Property *p,void *page) { \
    (void)p; (void)page; return video_get(out,id); }
VIDEO_GETTER(V_SAMPLES)
VIDEO_GETTER(V_SAMPLE_CHOICES)
VIDEO_GETTER(V_BLUR)
VIDEO_GETTER(V_COCKPIT)
VIDEO_GETTER(V_CAL)
VIDEO_GETTER(V_4K)
VIDEO_GETTER(V_QUALITY)
VIDEO_GETTER(V_SPEEDS)
VIDEO_GETTER(V_SWITCHES)
#undef VIDEO_GETTER

static int read_index(Byte *box,int max) {
    int n;
    return box && memory_read(box+0x28,&n,4) && n>=0 && n<=max ? n : -1;
}
static void set_speed(Property *p,void *page,Byte *box) {
    (void)p;
    int n=read_index(box,2);
    // A binding echo on opening the page must not quantize custom INI values.
    if (n<0 || n==speed_index(values[BLUR])) return;
    values[BLUR]=speeds[n];
    notify_video(page,V_BLUR);
}
static void set_cockpit(Property *p,void *page,Byte *box) {
    (void)p;
    int n=read_index(box,1);
    if (n<0 || n==values[COCKPIT]) return;
    *cockpit=values[COCKPIT]=n;
    notify_video(page,V_COCKPIT);
}
static void set_4k(Property *p,void *page,Byte *box) {
    (void)p;
    int n=read_index(box,1);
    if (n<0 || n==values[LIVERY_4K]) return;
    values[LIVERY_4K]=n;
    notify_video(page,V_4K);
}
static void set_samples(Property *p,void *page,Byte *box){
    (void)p;
    int n=read_index(box,5);
    if(n<0 || n==values[PHOTO_PRESET])return;
    values[PHOTO_PRESET]=n;
    notify_video(page,V_SAMPLES);
}
static void reset_video(void) {
    values[PHOTO_PRESET]=0;
    values[LIVERY_4K]=0;
    values[BLUR]=speeds[1];
    *cockpit=values[COCKPIT]=1;
}

// Native option items hold an IDisplayString reference. The initial reference
// keeps these immutable labels alive even if the UI releases its own copies.
typedef struct { void *table; const wchar_t *text; int capacity,refs; } Label;
static Label words[5][3];
static wchar_t choice_labels[5][3][128];

static int make_choices(unsigned group) {
    if (collections[group]) return 1;
    void *list=((void *(*)(size_t,void *))(image+0x2fb948))(0x58,image+0x1d8e060);
    if (!list) return 0;
    ((void *(*)(void *))(image+0x4b2ad0))(list);
    static Label samples[6],grids[GRID_VARIANTS+1];
    static wchar_t grid_words[GRID_VARIANTS+1][96];
    if(group==6){
        const LocalizedText *t=fm6_localized_text();
        const GridText *g=t->grid;
        for(unsigned i=0;i<=GRID_VARIANTS;i++){
            const wchar_t *word=i?g->labels[i-1]:t->choices[2];
            word = localized_upper(word, grid_words[i], 96);
            grids[i]=(Label){NULL,word,0,1};
        }
    }
    static wchar_t upper[128];
    static Label units[2][4];
    if(group==7 || group==8){
        static const wchar_t *const symbols[2][3]={{L"hp",L"PS",L"kW"},{L"N/mm",L"lb/in",L"kgf/mm"}};
        const wchar_t *word=fm6_localized_text()->default_choice;
        static wchar_t default_unit[128];
        word = localized_upper(word, default_unit, 128);
        for(unsigned i=0;i<4;i++)units[group-7][i]=(Label){NULL,i?symbols[group-7][i-1]:word,0,1};
    }
    if(group==5){
        const wchar_t *word=fm6_localized_text()->default_choice;
        word = localized_upper(word, upper, 128);
        for(unsigned i=0;i<6;i++)samples[i]=(Label){NULL,i?sample_words[i]:word,0,1};
    }
    const LocalizedText *language = fm6_localized_text();
    const wchar_t *const options[5][3] = {
        {language->motion_choices[0], language->motion_choices[1], language->motion_choices[2]},
        {language->choices[2], language->choices[0]},
        {language->choices[0], language->choices[1], language->choices[2]},
        {language->default_choice, language->choices[0]},
        {language->default_choice, language->choices[2]}
    };
    static const int counts[] = {3, 2, 3, 2, 2, 6, GRID_VARIANTS + 1, 4, 4};
    for (int i = 0; i < counts[group]; ++i) {
        Label *word;
        if (group < 5) {
            word = &words[group][i];
            word->text = localized_upper(options[group][i], choice_labels[group][i], 128);
            word->refs = 1;
        } else if (group == 5) word = &samples[i];
        else if (group == 6) word = &grids[i];
        else word = &units[group - 7][i];
        word->table=image+0x19fd1f8;
        void *item=NULL;
        ((void **(*)(void **,int *,Label **))(image+0x4c72fc))(&item,&i,&word);
        if (!item) { release_ui(list); return 0; }
        ((void (*)(void *,int,void *))(image+0x4b2cb8))(list,i,item);
        release_ui(item);
    }
    collections[group]=list;
    return 1;
}
static int register_video(void) {
    if (video_ready) return 1;
    static const char *const keys_video[]={"EoBlur","EoCockpit","EoCal","EoLivery4K","EoSamples","EoSpeeds","EoSwitches","EoQuality","EoSampleChoices"};
    static void *const gets[]={get_V_BLUR,get_V_COCKPIT,get_V_CAL,get_V_4K,get_V_SAMPLES,get_V_SPEEDS,get_V_SWITCHES,get_V_QUALITY,get_V_SAMPLE_CHOICES};
    static void *const sets[]={set_speed,set_cockpit,NULL,set_4k,set_samples,NULL,NULL,NULL,NULL};
    Byte *owner=image+0x1d75920;
    Link **list=(Link **)(owner+0x40);
    if (!memory_is_writable(list,8) || !make_choices(0) || !make_choices(1) || !make_choices(3) || !make_choices(5)) return 0;
    void *integer=((void *(*)(int))(image+0x401ae8))(0);
    void *collection=((void *(*)(int))(image+0x3fef68))(0);
    Link *head=*list;
    typedef void *(*Ctor)(Property *,void *,const char *,void *,void *,void *,void *);
    for (unsigned i=0;i<V_COUNT;++i) {
        Property *p=video_props+i;
        void *type=i<V_SPEEDS?integer:collection;
        ((Ctor)(image+0x2e19cc))(p,owner,keys_video[i],type,NULL,gets[i],sets[i]);
        if (p->vtable!=image+0x1998728 || p->owner!=owner || p->type!=type ||
            p->getter!=gets[i] || p->setter!=sets[i]) return 0;
        video_links[i]=(Link){p,head};
        head=video_links+i;
    }
    *list=head;
    video_ready=1;
    return 1;
}

typedef struct {void **table;void *page;unsigned action;} VideoAction;
typedef struct {VideoAction storage;VideoAction *target;} VideoFunction;
_Static_assert(sizeof(VideoAction)==24,"FM6 inline callback size");
static void *clone_action(VideoAction *self,void *out) {
    if (!out) out=((void *(*)(void))(image+0xbaa0c8))();
    if (out) memory_copy(out,self,sizeof(*self));
    return out;
}
static void free_action(VideoAction *self,Byte owned) {
    if (owned) ((void (*)(void *))(image+0x12d958))(self);
}
static void *action_type(void *self) { (void)self;return NULL; }
static void *find_control(void *page,const char *name) {
    _Alignas(16) Byte key[0x48]={0};
    void *scope=NULL;
    ((void (*)(void *,const char *,int))(image+0x1128a4))(key,name,-1);
    void *control=((void *(*)(void *,void *,void **))(image+0x18246c))(page,key,&scope);
    ((void (*)(void *))(image+0x1821d0))(key);
    return control;
}
// Mirror HudOptions' initial focus through the UIElement input interface.
static void focus_brightness(void *page) {
    Byte *button=find_control(page,"EoBrightness");
    if (!button || *(void **)(button+0xa8)!=image+0x1a14ee8) return;
    ((void (*)(void *))(image+0x378c2c))(button+0xa8);
}
static void video_activate(void *page) {
    if (page && video_ready && !calibration) focus_brightness(page);
}
static int brightness_focused(void *page) {
    void *button=find_control(page,"EoBrightness"),*value=NULL;
    if (!button) return 0;
    void *property=*(void **)(image+0x1d82350);
    if (!property) return 0;
    ((void **(*)(void *,void **,void *))(image+0x1189c8))(button,&value,property);
    int focused=value && *((Byte *)value+0x28);
    release_ui(value);
    return focused;
}
static Byte video_action(VideoAction *self) {
    void *page=self->page;
    if (self->action==0x44) {
        if (!calibration) {
            reset_video();
            notify_video(page,V_SAMPLES);
            notify_video(page,V_BLUR);
            notify_video(page,V_COCKPIT);
            notify_video(page,V_4K);
        }
    } else if (calibration || (self->action==0x12 && brightness_focused(page))) {
        calibration=!calibration;
        notify_video(page,V_CAL);
        if (!calibration) focus_brightness(page);
    } else {
        if (self->action==0x2d) {
            values[PHOTO_PRESET]=saved_samples;
            values[LIVERY_4K]=saved_4k;
            values[BLUR]=saved_blur;
            *cockpit=values[COCKPIT]=saved_cockpit;
        } else if (self->action==0x12 && active) save_settings(video_settings);
        void *result=NULL;
        ((void (*)(void *,void **))(*(void ***)page)[0x518/8])(page,&result);
        release_ui(result);
    }
    return 1;
}
static void video_init(void *page) {
    ((void (*)(void *))(image+0xcaf580))(page);
    if (!video_ready || !find_control(page,"EoBrightness")) return;
    saved_samples=values[PHOTO_PRESET];
    saved_4k=values[LIVERY_4K];
    saved_blur=values[BLUR];
    saved_cockpit=values[COCKPIT];
    calibration=0;
    notify_video(page,V_CAL);
    focus_brightness(page);
    static void *table[]={clone_action,clone_action,video_action,action_type,free_action};
    static const unsigned actions[]={0x12,0x2d,0x44};
    for (unsigned i=0;i<ARRAY_COUNT(actions);++i) {
        VideoFunction f={{table,page,actions[i]},NULL};
        f.target=&f.storage;
        ((void (*)(void *,unsigned,VideoFunction *))(image+0x378018))(page,actions[i],&f);
    }
}

#include "fm6/video_layout.h"

// Preserve FM6's X prompt, calibration targets and original Back footer.
static int video_layout(char *src,size_t len,char *dst,size_t used) {
    const char *part=text_find_unique(dst,used,"<Grid><StackPanel x:Name=\"StackPanel_PressXTextContainer\"");
    const char *end=text_find_unique(dst,used,"</local:ZPanel></Page>");
    if (!part || !end || part>=end) return 0;
    const size_t prefix=sizeof(video_start)-1,suffix=sizeof(video_end)-1;
    size_t middle=end-part;
    if (prefix+middle+suffix>len) return 0;
    const LocalizedText *text=fm6_localized_text();
    const char *tokens[] = {"@MOTION@", "@LIVERY@", "@SAMPLE_NAME@", "@MOTION_DESC@", "@SAMPLE_DESC@", "@LIVERY_DESC@"};
    const char *fields[] = {text->motion_label, text->settings_names[9], text->settings_names[2],
                            text->motion_description, text->settings_descriptions[2], text->settings_descriptions[9]};
    char upper[3][512];
    for (unsigned i = 0; i < ARRAY_COUNT(upper); ++i)
        if (localized_upper_utf8(fields[i], upper[i], sizeof(upper[i]))) fields[i] = upper[i];
    const char *cursor=video_start;
    char *out=src,*limit=src+len-middle-suffix;
    for(unsigned i=0;i<ARRAY_COUNT(tokens);i++){
        const char *at=text_find(cursor,video_start+prefix-cursor,tokens[i]);
        if(!at || at-cursor>limit-out)return 0;
        memory_copy(out,cursor,at-cursor);out+=at-cursor;
        cursor=at+text_length(tokens[i]);
        for(const char *v=fields[i];*v;v++){
            const char *escape=*v=='&'?"&amp;":*v=='<'?"&lt;":*v=='"'?"&quot;":NULL;
            size_t n=escape?text_length(escape):1;
            if(n>(size_t)(limit-out))return 0;
            memory_copy(out,escape?escape:v,n);out+=n;
        }
    }
    size_t tail=video_start+prefix-cursor;
    if(tail>(size_t)(limit-out))return 0;
    memory_copy(out,cursor,tail);out+=tail;
    memory_copy(out,part,middle);out+=middle;
    memory_copy(out,video_end,suffix);out+=suffix;
    return localize_page(src, out - src, len, text);
}
