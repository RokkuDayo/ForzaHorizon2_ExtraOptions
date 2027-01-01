#include "shared/photo_part_rows.h"

#define EVENT_PAIR(id,label) {#id ":open",#id ":close"},
typedef struct {char open[32],close[32];} PartPair;
static const PartPair part_pairs[]={PHOTO_PARTS(EVENT_PAIR)};
#undef EVENT_PAIR

static struct {
    void *page,*proxy,*actual;
    unsigned char *car,*animator,*graph,*asset;
    unsigned mask,current,initial,row,previous,stick;
    int open,consume,prompt,damage_prompt,added,ready,first_layout_done,layout_ticks;
    uint64_t repeat,retry,close_at;
    PartPair events[PART_COUNT];
} parts;
static void *volatile lod_target;
#define PART_NAMES(id,label) "EoHas" #id,"EoSelected" #id,"EoOpen" #id,
static const char *const part_names[]={"EoParts","EoPartPrompt","EoCameraUI",PHOTO_PARTS(PART_NAMES)"EoDamagePrompt"};
#undef PART_NAMES
static Property part_props[ARRAY_COUNT(part_names)];
static Link part_links[ARRAY_COUNT(part_names)];

static int part_value(unsigned i){
    int visible=parts.open || parts.close_at;
    if(i<3)return i==0?visible:i==1?parts.prompt&&!visible:!visible;
    if(i==ARRAY_COUNT(part_names)-1)return parts.damage_prompt&&!visible;
    unsigned row=(i-3)/3,bit=1u<<row;
    return i%3==0?!!(parts.mask&bit):i%3==1?parts.row==row:!!(parts.current&bit);
}
static void **part_get(void **out,Property *p,void *page){
    (void)page;
    Byte value=part_value((unsigned)(p-part_props));
    return ((void **(*)(void **,Byte *))(image+0x34b164))(out,&value);
}
static void parts_refresh(void){
    if(!image)return;
    for(unsigned i=0;i<ARRAY_COUNT(part_props);++i)((void (*)(void *,Property *))(image+0x2e200c))(parts.page,part_props+i);
}
static void part_sound(const char *path){
    if(!image)return;
    void *audio=*(void **)(image+0x1dfafb0);
    if(!audio)return;
    uintptr_t name[4]={0,0,0,15};
    ((void *(*)(void *,const char *))(image+0x12c0f4))(name,path);
    ((void (*)(void *,void *))(*(void ***)audio)[1])(audio,name);
}

// The native event dictionary uses an MSVC small string and a sentinel.
static int part_event(unsigned char *g,const char *event){
    struct {union {char buf[16];const char *ptr;} s;size_t len,cap;} key={0};
    key.len=text_length(event);key.cap=15;
    if(key.len<16)memory_copy(key.s.buf,event,key.len);
    else {key.s.ptr=event;key.cap=key.len;}
    void *entry=NULL;
    ((void *(*)(void *,void **,void *))(image+0x278b40))(g+0x218,&entry,&key);
    return entry && entry!=*(void **)(g+0x218);
}
static void parts_detail(unsigned char *graph,unsigned detail){
    ((void (*)(void *,unsigned))(image+0x27918c))(graph,detail);
}
static int parts_apply(unsigned target){
    unsigned changed=parts.current^target;
    unsigned char *a=parts.animator,*g=parts.graph;
#ifdef FH2_TWEAKS_TEST
    if(!image){parts.current=target;return 0;}
#endif
    if(!changed || !a || *(void **)(parts.car+0x4e18)!=a || *(void **)(a+0x1a8)!=g ||
       !*(void **)(g+0xf0) || !a[0x24] || !a[0x1c])return 0;
    void *context=((void *(*)(void))(image+0x55f14c))();
    if(!context)return 0;
    unsigned detail=*(unsigned *)(g+0x10);
    typedef void (*Step)(void *,float,int,void *,int);
    Step step=(Step)(image+0x165588);
    int animated=*(int *)(a+0x14)!=-1;
    if(detail)parts_detail(g,0);
    step(g,0.016f,animated,NULL,1);
    for(unsigned i=0;i<PART_COUNT;i++)if(changed&(1u<<i))
        ((void (*)(void *,const char *))(image+0x27882c))(g,
            target&(1u<<i)?parts.events[i].open:parts.events[i].close);
    // Advance the body only, then sample and publish through the same forced
    // update used during car setup. No physics or global clock change.
    step(g,0.016f,animated,NULL,1);
    step(g,30.0f,animated,NULL,1);
    unsigned char divisor=a[0x1c];
    a[0x1c]=1;
    ((void (*)(void *,float,void *,int))(image+0x165418))(a,0.0f,context,1);
    a[0x1c]=divisor;
    ((void (*)(void *))(image+0x5313a8))(context);
    if(detail)parts_detail(g,detail);
    parts.current=target;
    return 1;
}

// Request layers on the render queue. Preserve other streaming requests.
static void part_layers(unsigned char *actual,unsigned char *args){
    unsigned char *asset=*(unsigned char **)(actual+0x11a0);
    if(!asset)return;
    unsigned short wanted=*(unsigned short *)(asset+0xa2);
    int remove=args[8];
    if(!!(wanted&1)==remove)
        ((void (*)(void *,unsigned short,int))(image+0x333114))(asset,remove?wanted&~1u:1,remove);
}
static int queue_layers(int remove){
    unsigned char *p=parts.proxy;
    void *queue=*(void **)(p-8);
    if(!queue)return 0;
    unsigned char *args=((unsigned char *(*)(void *,unsigned))(image+0x15de14))(queue,16);
    if(!args)return 0;
    *(void **)args=image+0x1a04cd8;
    *(uint64_t *)(args+8)=remove;
    ((void (*)(void *,void *,void *,unsigned,void *,int))(image+0x19519c))
        (p-16,(void *)part_layers,parts.actual,16,args,1);
    return 1;
}
static unsigned char parts_lod(unsigned char *actual,void *view,unsigned char *requested){
    unsigned char level=((unsigned char (*)(void *,void *,unsigned char *))(image+0x18defc))(actual,view,requested);
    if(actual==__atomic_load_n(&lod_target,__ATOMIC_ACQUIRE)){
        unsigned char *asset=*(unsigned char **)(actual+0x11a0);
        if(asset && (asset[0xa0]&1)){
            if(requested)*requested=0xff;
            return 0xff;
        }
    }
    return level;
}
static void parts_end(void){
    __atomic_store_n(&lod_target,NULL,__ATOMIC_RELEASE);
    if(parts.car){
        parts_apply(parts.initial);
        if(parts.added && *(void **)(parts.car+0x4e00)==parts.proxy &&
           *(void **)((unsigned char *)parts.proxy+8)==parts.actual)queue_layers(1);
        ((void (*)(void *))(image+0x161b44))(parts.car);
    }
    static const __typeof__(parts) empty={0};
    memory_copy(&parts,&empty,sizeof(parts));
}
static void discover_parts(void *page){
    Byte *car=photo_car(page),*proxy=photo_ptr(car,0x4e00),*actual=photo_ptr(proxy,8);
    if(!actual)return;
    unsigned char *a=*(unsigned char **)(car+0x4e18);
    unsigned char *g=a?*(unsigned char **)(a+0x1a8):NULL;
    unsigned char *asset=*(unsigned char **)((unsigned char *)actual+0x11a0);
    if(!asset)return;
    if(!parts.car){
        ((void (*)(void *))(image+0x4f8540))(car);
        parts.car=car;parts.proxy=proxy;parts.actual=actual;parts.asset=asset;
        if(!(asset[0xa2]&1))parts.added=queue_layers(0);
        __atomic_store_n(&lod_target,actual,__ATOMIC_RELEASE);
    }
    if(car!=parts.car || !g || !*(void **)(g+0x218) || !*(void **)(g+0x228) ||
       !*(size_t *)(g+0x248) || *(size_t *)(g+0x240)>65535)return;
    parts.animator=a;parts.graph=g;
    for(unsigned i=0;i<PART_COUNT;i++){
        PartPair *e=parts.events+i;
        *e=part_pairs[i];
        if(!part_event(g,e->open)){e->open[0]-=32;e->close[0]-=32;}
        if(!part_event(g,e->open)||!part_event(g,e->close))continue;
        if(!parts.mask)parts.row=i;
        parts.mask|=1u<<i;
    }
    if(car[0x50b2])
        parts.initial=parts.mask&((1u<<PART_headlightL)|(1u<<PART_headlightR));
    parts.current=parts.initial;
}

static int parts_blocked(void){return parts.open||parts.consume||parts.close_at;}
static void parts_input(unsigned,unsigned,uint64_t,void *);
// Arm R3 only after observing a release on the active photo page.
static unsigned parts_edges(unsigned buttons,int prompt){
    unsigned pressed=buttons&~parts.previous;
    parts.previous=prompt?buttons:0xffff;
    return prompt?pressed:0;
}
// Let the dialog finish its exit storyboard before collapsing the overlay.
static void parts_finish_close(uint64_t now){
    if(parts.close_at && now>=parts.close_at){
        parts.close_at=0;
        parts_refresh();
    }
}
// F730 uses this dispatcher for EffectsModeOn/Off at 0xbd4f96 and 0xbd5379.
static void parts_transition(void *page){
    if(!page)return;
    ((Byte (*)(void *,const char *,const char *,Byte))(image+0x3a2ca8))
        (page,"LayoutRoot",parts.open?"EoPartsIn":"EoPartsOut",1);
}
// On first use the glass and its content templates are created on layout.
// Give them a full visible frame before firing the native entry event.
static void parts_first_layout(void *page){
    if(!parts.layout_ticks)return;
    if(!parts.open){parts.layout_ticks=0;return;}
    if(--parts.layout_ticks)return;
    parts.first_layout_done=1;
    parts_transition(page);
}
static void parts_tick(void *page){
    unsigned char *p=page;
    uint64_t now=GetTickCount64();
    if(!parts.page){parts.page=page;parts.previous=0xffff;}
    if(parts.page!=page)return;
    parts_finish_close(now);
    int normal=*(int *)(p+0x1044)==0;
    int discover=normal && !parts.mask && now>=parts.retry;
    if(discover){
        parts.retry=now+300;
        discover_parts(page);
        if(parts.mask)parts_refresh();
    }
    unsigned char loaded=0;
    if(parts.asset && !parts.ready && memory_read(parts.asset+0xa0,&loaded,1) && (loaded&1)){
        parts.ready=1;
        ((Byte *)page)[0x10bd]=1;
    }
    int prompt=normal && parts.mask;
    int damage=normal && (parts.car || (discover?photo_proxy(p)!=NULL:parts.damage_prompt));
    if(damage!=parts.damage_prompt || prompt!=parts.prompt){
        parts.damage_prompt=damage;
        parts.prompt=prompt;
        if(!prompt)parts.open=0;
        parts_refresh();
    }
    parts_first_layout(page);
    MakePad pad;
    if(!make_controller || make_controller(0,&pad)){
        int was_open=parts.open;
        parts.open=parts.consume=parts.stick=0;
        parts.previous=0xffff;
        if(was_open)parts_refresh();
        return;
    }
    short raw;
    memory_copy(&raw,pad.rest+4,2);
    float y=raw/32768.f;
    unsigned buttons=pad.buttons;
    if(y>0.55f)parts.stick=1;
    else if(y< -0.55f)parts.stick=2;
    else if(y> -0.32f && y<0.32f)parts.stick=0;
    if(!(buttons&3))buttons|=parts.stick;
    unsigned pressed=parts_edges(buttons,prompt);
    if(!(buttons&0x7083))parts.consume=0;
    if(!prompt || parts.close_at)return;
    parts_input(pressed,buttons,now,page);
}
static void parts_input(unsigned pressed,unsigned buttons,uint64_t now,void *page){
    int was_open=parts.open;
    if(!parts.open){
        if(!(pressed&0x80))return;
        parts.open=1;parts.repeat=now+350;
        part_sound("/Master/UI/UI_Nav_PopUp");
    }else if(pressed&0x2080){
        parts.open=0;parts.consume=1;
        // FM6 plays Back for B itself. R3 needs its own cue.
        if(!(pressed&0x2000))part_sound("/Master/UI/UI_Nav_Back");
        parts.close_at=now+233;
    }else if((buttons&3) && ((pressed&3)||now>=parts.repeat)){
        unsigned old=parts.row;
        unsigned step=(buttons&1)?PART_COUNT-1:1;
        do {parts.row=(parts.row+step)%PART_COUNT;}while(!(parts.mask&(1u<<parts.row)));
        parts.repeat=now+((pressed&3)?350:115);
        if(old==parts.row)return;
        part_sound("/Master/UI/UI_Nav_Move");
    }else if(pressed&0x5000){
        if(parts_apply(pressed&0x4000?parts.initial:parts.current^(1u<<parts.row)))
            ((Byte *)page)[0x10bd]=1;
        part_sound("/Master/UI/UI_Nav_Toggle");
    }else return;
    parts_refresh();
    if(was_open==parts.open)return;
    if(parts.open && !parts.first_layout_done){
        parts.layout_ticks=2;
        return;
    }
    if(parts.layout_ticks){
        parts.layout_ticks=0;
        parts.close_at=0;
        parts_refresh();
        return;
    }
    parts_transition(page);
}

// Only these callbacks belong to F730. Consume the closing press until release.
#define PART_KEY(name,rva) static unsigned char name(void *self,void *key){ \
    if(parts_blocked())return 1; \
    return ((unsigned char (*)(void *,void *))(image+rva))(self,key); }
PART_KEY(part_take,0xbeef18)
PART_KEY(part_effects,0xbee438)
PART_KEY(part_exit,0xbeefa4)
PART_KEY(part_focus,0xbeed14)
PART_KEY(part_lights,0xbeecac)
// RB is unused in camera view. Keep the native vignette and save handlers.
static unsigned char part_style(void *self,void *key){
    if(parts_blocked())return 1;
    Byte *page=((Byte **)self)[1];
    if(*(int *)(page+0x1044)!=0)
        return ((unsigned char (*)(void *,void *))(image+0xbee2b8))(self,key);
    if(page!=parts.page)return 0;
    Byte *proxy=photo_proxy(page);
    // Both supported CCarPresentationDeferred tables expose ResetDamage here.
    if(!proxy || photo_ptr(photo_ptr(proxy,0),0x188)!=image+0x1ed000)return 0;
    ((void (*)(void *))(image+0x1ed000))(proxy);
    page[0x10bd]=1;
    part_sound("/Master/UI/UI_Nav_Accept");
    return 1;
}
PART_KEY(part_hide,0xbee5c0)
PART_KEY(part_extra,0xbee6c4)
#undef PART_KEY
static void part_camera(Byte *camera,float dt,Byte flag){
    // The unfocused branch zeros both movement and zoom before integration.
    Byte saved=camera[0x288];
    int blocked=parts_blocked();
    if(blocked)camera[0x288]=0;
    ((void (*)(Byte *,float,Byte))(image+0xd11d38))(camera,dt,flag);
    if(blocked)camera[0x288]=saved;
}
// Both the Exit command and the page transition enter F730 cleanup here.
// Publish the original pose before the game restores lights and releases the camera.
static void part_leave(Byte *page){
    if(parts.page==page)parts_apply(parts.initial);
    ((void (*)(Byte *))(image+0xbd5480))(page);
}
static uintptr_t part_update(Byte *page){
    if(photo_ready)parts_tick(page);
    return ((uintptr_t (*)(Byte *))(image+0xbe5d10))(page);
}

#define PART_VIS(key) " Visibility=\"{Binding " key ", Converter={StaticResource BoolVisConverter}}\""
#define PART_ITEM(id,label) \
    "<ToggleButton Style=\"{StaticResource EoPartCheck}\" Tag=\"" label "\" IsChecked=\"{Binding EoOpen" #id ", Mode=OneWay}\" IsHitTestVisible=\"{Binding EoSelected" #id "}\"" PART_VIS("EoHas" #id) "/>"
// F113 dialog and row timings, driven by F730's LayoutRoot state manager.
static const char part_states[]=
    "<VisualStateGroup x:Name=\"EoPartsStates\">"
    "<VisualState x:Name=\"EoPartsIn\">"
    "<Storyboard>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetName=\"EoPartsLayer\" Storyboard.TargetProperty=\"(UIElement.Opacity)\">"
            "<EasingDoubleKeyFrame KeyTime=\"0\" Value=\"0\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.084\" Value=\"1\"/>"
        "</DoubleAnimationUsingKeyFrames>"
        "<StringAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:EventFire.EventName)\" Storyboard.TargetName=\"EoGlassEvent\">"
            "<DiscreteStringKeyFrame KeyTime=\"{StaticResource BeginTransitionKeyTime}\" Value=\"TransitionIn_Start\"/>"
        "</StringAnimationUsingKeyFrames>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\" Storyboard.TargetName=\"EoDialog\">"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.000\" Value=\"0\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.084\" Value=\"0\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.251\" Value=\"1\"/>"
        "</DoubleAnimationUsingKeyFrames>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\" Storyboard.TargetName=\"EoRows\">"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.000\" Value=\"0\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.417\" Value=\"0\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.584\" Value=\"1\"/>"
        "</DoubleAnimationUsingKeyFrames>"
    "</Storyboard>"
    "</VisualState>"
    "<VisualState x:Name=\"EoPartsOut\">"
    "<Storyboard>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetName=\"EoPartsLayer\" Storyboard.TargetProperty=\"(UIElement.Opacity)\">"
            "<EasingDoubleKeyFrame KeyTime=\"0\" Value=\"1\"/>"
            "<DiscreteDoubleKeyFrame KeyTime=\"0:0:0.233\" Value=\"1\"/>"
        "</DoubleAnimationUsingKeyFrames>"
        "<StringAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:EventFire.EventName)\" Storyboard.TargetName=\"EoGlassEvent\">"
            "<DiscreteStringKeyFrame KeyTime=\"{StaticResource BeginTransitionKeyTime}\" Value=\"TransitionOut_Start\"/>"
        "</StringAnimationUsingKeyFrames>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\" Storyboard.TargetName=\"EoDialog\">"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.000\" Value=\"1\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.167\" Value=\"0\"/>"
        "</DoubleAnimationUsingKeyFrames>"
        "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\" Storyboard.TargetName=\"EoRows\">"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.000\" Value=\"1\"/>"
            "<EasingDoubleKeyFrame KeyTime=\"0:0:0.167\" Value=\"0\"/>"
        "</DoubleAnimationUsingKeyFrames>"
    "</Storyboard>"
    "</VisualState>"
    "</VisualStateGroup>";
static const char parts_overlay[]=
    // Keep the glass in layout but transparent until the entry storyboard starts.
    "<Grid x:Name=\"EoPartsLayer\" Width=\"1920\" Height=\"1080\" Opacity=\"0\"" PART_VIS("EoParts") ">"
    "<ContentControl x:Name=\"EoGlass\" Style=\"{StaticResource ModalBoxGlassBgContentControlStyle}\">"
    "<ContentControl Style=\"{StaticResource ModalBoxBgContentControlStyle}\">"
    "<Grid x:Name=\"EoDialog\" Opacity=\"0\" MinWidth=\"378\"><StackPanel>"
    "<ContentControl Content=\"@lo:vehicleParts@\" Style=\"{StaticResource DialogHeaderStyle}\"/>"
    "<Viewbox StretchDirection=\"DownOnly\" MaxHeight=\"810\" Margin=\"30,0,30,30\">"
    "<StackPanel x:Name=\"EoRows\" Width=\"390\"><StackPanel.Resources>"
    // F113's CheckBoxControlStyle is scene-local. Drive focus from our cursor.
    "<Style x:Key=\"EoPartCheck\" TargetType=\"{x:Type ToggleButton}\">"
    "<Setter Property=\"Focusable\" Value=\"False\"/><Setter Property=\"Height\" Value=\"34\"/><Setter Property=\"Margin\" Value=\"0,1\"/>"
    "<Setter Property=\"Template\"><Setter.Value><ControlTemplate TargetType=\"{x:Type ToggleButton}\">"
    "<Grid><Border x:Name=\"Outline\" BorderThickness=\"2\"/>"
    "<Grid Width=\"18\" Height=\"18\" HorizontalAlignment=\"Left\" Margin=\"8,0,0,0\">"
    "<Rectangle x:Name=\"Box\" Fill=\"{StaticResource MidGrayBrush}\" Effect=\"{StaticResource DefaultDropShadowEffect}\"/>"
    "<Rectangle x:Name=\"Inset\" Fill=\"{StaticResource DarkestGrayBrush}\" Margin=\"3\"/></Grid>"
    "<TextBlock x:Name=\"Label\" Text=\"{Binding RelativeSource={RelativeSource TemplatedParent}, Path=Tag}\" Style=\"{StaticResource BaseTextBlockStyle}\" FontSize=\"20\" Foreground=\"White\" Margin=\"44,0,0,0\" VerticalAlignment=\"Center\"/></Grid>"
    "<ControlTemplate.Triggers><Trigger Property=\"IsChecked\" Value=\"True\"><Setter TargetName=\"Inset\" Property=\"Opacity\" Value=\"0\"/></Trigger>"
    "<Trigger Property=\"IsHitTestVisible\" Value=\"True\"><Setter TargetName=\"Outline\" Property=\"BorderBrush\" Value=\"#008BAE\"/>"
    "<Setter TargetName=\"Label\" Property=\"Foreground\" Value=\"#00E5FF\"/><Setter TargetName=\"Box\" Property=\"Fill\" Value=\"#00A8ED\"/></Trigger>"
    "</ControlTemplate.Triggers></ControlTemplate></Setter.Value></Setter></Style></StackPanel.Resources>"
    PHOTO_PARTS(PART_ITEM)
    "</StackPanel></Viewbox></StackPanel></Grid></ContentControl></ContentControl></Grid>"
    "<local:EventFire x:Name=\"EoGlassEvent\" TargetName=\"EoGlass\"/>";
// Keep both sets of actions under the native, animated Control_Footer.
static const char part_footer[]="<Grid><Grid" PART_VIS("EoCameraUI") ">";
static const char part_actions[]="</Grid><Grid" PART_VIS("EoParts") ">"
        "<local:ControllerButtonPanel Style=\"{StaticResource HelpBarControllerButtonPanelStyle}\">"
        "<local:ControllerButtonControl Button=\"A\" Description=\"@eo:toggle@\"/>"
        "<local:ControllerButtonControl Button=\"B\" Description=\"@eo:back@\"/>"
        "<local:ControllerButtonControl Button=\"X\" Description=\"@eo:reset@\"/>"
        "</local:ControllerButtonPanel></Grid></Grid>";
static const char part_prompt[]="<local:ControllerButtonControl Button=\"R3\" Description=\"@eo:parts@\"" PART_VIS("EoPartPrompt") "/>";

static const char damage_prompt[]="<local:ControllerButtonControl Button=\"RBumper\" Description=\"@eo:resetDamage@\"" PART_VIS("EoDamagePrompt") "/>";

#undef PART_ITEM
#undef PART_VIS

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fm6TestPhotoPage(void *page,int open){parts.page=page;parts.open=open;}
__declspec(dllexport) unsigned Fm6TestPartsLayout(void){
    parts_first_layout(NULL);
    return parts.layout_ticks+4*parts.first_layout_done;
}
__declspec(dllexport) unsigned Fm6TestPartsFade(unsigned ms){
    parts_finish_close(1000+ms);
    return part_value(0)+2*parts.open;
}
__declspec(dllexport) unsigned Fm6TestPartsInput(unsigned pressed){
    if(pressed==0x10000){
        parts_end();
        parts.previous=0xffff;
        parts.mask=65;parts.initial=parts.current=64;parts.prompt=1;
    }else parts_input(parts_edges(pressed,1),pressed,1000,NULL);
    return parts.current | (parts.row<<20) | (parts.open<<28) | (part_value(1)<<29);
}
#endif
