#include "shared/photo_part_rows.h"

#define EVENT_PAIR(id,label) {#id ":open",#id ":close"},
typedef struct {char open[32],close[32];} PartPair;
static const PartPair part_pairs[]={PHOTO_PARTS(EVENT_PAIR)};
#undef EVENT_PAIR

static struct {
    void *page,*proxy,*actual;
    unsigned char *car,*animator,*graph,*asset;
    unsigned mask,current,initial,row,previous,stick;
    int open,consume,prompt,added,ready;
    uint64_t repeat,retry;
    PartPair events[PART_COUNT];
} parts;
static void *volatile lod_target;
static NativeProperty part_props[3+3*PART_COUNT];
static Link part_links[ARRAY_COUNT(part_props)];
#define PART_NAMES(id,label) "EoHas" #id,"EoSelected" #id,"EoOpen" #id,
static const char *const part_names[]={"EoParts","EoPartPrompt","EoCameraUI",PHOTO_PARTS(PART_NAMES)};
#undef PART_NAMES

static int part_value(unsigned i){
    if(i<3)return i==0?parts.open:i==1?parts.prompt&&!parts.open:!parts.open;
    unsigned row=(i-3)/3,bit=1u<<row;
    return i%3==0?!!(parts.mask&bit):i%3==1?parts.row==row:!!(parts.current&bit);
}
static void **part_get(void **out,NativeProperty *p,void *page){
    (void)page;
    int value=part_value((unsigned)(p-part_props));
    return ((void **(*)(void **,const int *))(image+0x296b00))(out,&value);
}
static void part_properties(Link **head,NativeProperty *original){
    for(unsigned i=0;i<ARRAY_COUNT(part_props);++i){
        NativeProperty *p=part_props+i;
        initialize_object(p);p->vtable=original->vtable;
        memory_copy((unsigned char *)p+0x28,(unsigned char *)original+0x28,0x30);
        p->name=part_names[i];p->getter=(void *)part_get;p->setter=NULL;
        part_links[i]=(Link){p,*head};*head=part_links+i;
    }
}
static void parts_refresh(void){
    if(!image)return;
    for(unsigned i=0;i<ARRAY_COUNT(part_props);++i)property_changed(parts.page,part_props+i);
}
static void part_sound(const char *path){
    if(!image)return;
    void *audio=*(void **)(image+0x25f88a0);
    if(!audio)return;
    uintptr_t name[4]={0,0,0,15};
    ((void *(*)(void *,const char *,size_t))(image+0x14a180))(name,path,text_length(path));
    ((void (*)(void *,void *))(*(void ***)audio)[1])(audio,name);
}

// The native event dictionary uses an MSVC small string and a sentinel.
static int part_event(unsigned char *g,const char *event){
    struct {union {char buf[16];const char *ptr;} s;size_t len,cap;} key={0};
    key.len=text_length(event);key.cap=15;
    if(key.len<16)memory_copy(key.s.buf,event,key.len);
    else {key.s.ptr=event;key.cap=key.len;}
    void *entry=NULL;
    ((void *(*)(void *,void **,void *))(image+0xb78c10))(g+0x1f0,&entry,&key);
    return entry && entry!=*(void **)(g+0x1f0);
}
static void parts_detail(unsigned char *graph,unsigned detail){
    *(unsigned *)(graph+8)=detail;
    ((void (*)(void *,const char *,float))(image+0xb76ff0))(graph,"GameInputs:AnimationLOD",(float)detail);
}
static int parts_apply(unsigned target){
    unsigned changed=parts.current^target;
    unsigned char *a=parts.animator,*g=parts.graph;
#ifdef FH2_TWEAKS_TEST
    if(!image){parts.current=target;return 0;}
#endif
    if(!changed || !a || *(void **)(parts.car+0x4c20)!=a || *(void **)(a+0x198)!=g ||
       !*(void **)(g+0xe8) || !a[0x14])return 0;
    void *context=((void *(*)(void))(image+0xc396c0))();
    if(!context)return 0;
    unsigned detail=*(unsigned *)(g+8);
    typedef void (*Step)(void *,float,int,void *,int);
    Step step=(Step)(image+0xb77230);
    int animated=*(int *)(a+12)!=-1;
    if(detail)parts_detail(g,0);
    step(g,0.016f,animated,NULL,1);
    for(unsigned i=0;i<PART_COUNT;i++)if(changed&(1u<<i))
        ((void (*)(void *,const char *))(image+0xb770d0))(g,
            target&(1u<<i)?parts.events[i].open:parts.events[i].close);
    // Advance the body only, then sample and publish through the same forced
    // update used during car setup. No physics or global clock change.
    step(g,0.016f,animated,NULL,1);
    step(g,30.0f,animated,NULL,1);
    unsigned char divisor=a[0x14];
    a[0x14]=1;
    ((void (*)(void *,float,void *,int))(image+0xb70120))(a,0.0f,context,1);
    a[0x14]=divisor;
    if(detail)parts_detail(g,detail);
    parts.current=target;
    return 1;
}

// Request layers on the render queue. Preserve other streaming requests.
static void part_layers(unsigned char *actual,unsigned char *args){
    unsigned char *asset=*(unsigned char **)(actual+0x10d0);
    if(!asset)return;
    unsigned short wanted=*(unsigned short *)(asset+0xa2);
    int remove=args[8];
    if(!!(wanted&1)==remove)
        ((void (*)(void *,unsigned short,int))(image+0x6ecb20))(asset,remove?wanted&~1u:1,remove);
}
static int queue_layers(int remove){
    unsigned char *p=parts.proxy;
    void *queue=*(void **)(p-8);
    if(!queue)return 0;
    unsigned char *args=((unsigned char *(*)(void *,unsigned))(image+0x7e1990))(queue,16);
    if(!args)return 0;
    *(void **)args=image+0x22ce0a8;
    *(uint64_t *)(args+8)=remove;
    ((void (*)(void *,void *,void *,unsigned,void *,int))(image+0x682460))
        (queue,(void *)part_layers,parts.actual,16,args,0);
    return 1;
}
static unsigned char parts_lod(unsigned char *actual,void *view,unsigned char *requested){
    unsigned char level=((unsigned char (*)(void *,void *,unsigned char *))(image+0x8737f0))(actual,view,requested);
    if(actual==__atomic_load_n(&lod_target,__ATOMIC_ACQUIRE)){
        unsigned char *asset=*(unsigned char **)(actual+0x10d0);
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
        if(parts.added && *(void **)(parts.car+0x4c18)==parts.proxy &&
           *(void **)((unsigned char *)parts.proxy+8)==parts.actual)queue_layers(1);
        ((void (*)(void *))(image+0x166110))(parts.car);
    }
    static const __typeof__(parts) empty={0};
    memory_copy(&parts,&empty,sizeof(parts));
}
static void discover_parts(void *page){
    void *proxy,*actual;
    unsigned char *car=fm5_parts_target(page,&proxy,&actual);
    if(!car)return;
    unsigned char *a=*(unsigned char **)(car+0x4c20);
    unsigned char *g=a?*(unsigned char **)(a+0x198):NULL;
    unsigned char *asset=*(unsigned char **)((unsigned char *)actual+0x10d0);
    if(!asset)return;
    if(!parts.car){
        ((void (*)(void *))(image+0x166100))(car);
        parts.car=car;parts.proxy=proxy;parts.actual=actual;parts.asset=asset;
        if(!(asset[0xa2]&1))parts.added=queue_layers(0);
        __atomic_store_n(&lod_target,actual,__ATOMIC_RELEASE);
    }
    if(car!=parts.car || !g || !*(void **)(g+0x1f0) || !*(void **)(g+0x200) ||
       !*(size_t *)(g+0x220) || *(size_t *)(g+0x218)>65535)return;
    parts.animator=a;parts.graph=g;
    for(unsigned i=0;i<PART_COUNT;i++){
        PartPair *e=parts.events+i;
        *e=part_pairs[i];
        if(!part_event(g,e->open)){e->open[0]-=32;e->close[0]-=32;}
        if(!part_event(g,e->open)||!part_event(g,e->close))continue;
        if(!parts.mask)parts.row=i;
        parts.mask|=1u<<i;
    }
    if(*(float *)((unsigned char *)actual+0x108c)>0.5f)
        parts.initial=parts.mask&((1u<<PART_headlightL)|(1u<<PART_headlightR));
    parts.current=parts.initial;
}

static int parts_blocked(void){return parts.open||parts.consume;}
static void parts_input(unsigned,unsigned,uint64_t,void *);
// Arm R3 only after observing a release on the active photo page.
static unsigned parts_edges(unsigned buttons,int prompt){
    unsigned pressed=buttons&~parts.previous;
    parts.previous=prompt?buttons:0xffff;
    return prompt?pressed:0;
}
static void parts_tick(void *page){
    unsigned char *p=page;
    uint64_t now=GetTickCount64();
    if(!parts.page){parts.page=page;parts.previous=0xffff;}
    if(parts.page!=page)return;
    int normal=can_reset_photo(page) && *(int *)(p+0xba4)==0;
    if(normal && !parts.mask && now>=parts.retry){
        parts.retry=now+300;
        discover_parts(page);
        if(parts.mask)parts_refresh();
    }
    unsigned char loaded=0;
    if(parts.asset && !parts.ready && memory_read(parts.asset+0xa0,&loaded,1) && (loaded&1)){
        parts.ready=1;
        restart_capture_settled(page);
    }
    int prompt=normal && parts.mask;
    if(prompt!=parts.prompt){
        parts.prompt=prompt;
        if(!prompt)parts.open=0;
        parts_refresh();
    }
    float y;
    unsigned buttons=fm5_parts_buttons(&y);
    if(y>0.55f)parts.stick=1;
    else if(y< -0.55f)parts.stick=2;
    else if(y> -0.32f && y<0.32f)parts.stick=0;
    if(!(buttons&3))buttons|=parts.stick;
    unsigned pressed=parts_edges(buttons,prompt);
    if(!(buttons&0x7083))parts.consume=0;
    if(!prompt)return;
    parts_input(pressed,buttons,now,page);
}
static void parts_input(unsigned pressed,unsigned buttons,uint64_t now,void *page){
    if(!parts.open){
        if(!(pressed&0x80))return;
        parts.open=1;parts.repeat=now+350;
        part_sound("/Master/UI/UI_Nav_PopUp");
    }else if(pressed&0x2080){
        parts.open=0;parts.consume=1;
        part_sound("/Master/UI/UI_Nav_Back");
    }else if((buttons&3) && ((pressed&3)||now>=parts.repeat)){
        unsigned old=parts.row;
        unsigned step=(buttons&1)?PART_COUNT-1:1;
        do {parts.row=(parts.row+step)%PART_COUNT;}while(!(parts.mask&(1u<<parts.row)));
        parts.repeat=now+((pressed&3)?350:115);
        if(old==parts.row)return;
        part_sound("/Master/UI/UI_Nav_Move");
    }else if(pressed&0x5000){
        if(parts_apply(pressed&0x4000?parts.initial:parts.current^(1u<<parts.row)))
            restart_capture_settled(page);
        part_sound("/Master/UI/UI_Nav_Toggle");
    }else return;
    parts_refresh();
}

// Only these callbacks belong to F730. Consume the closing press until release.
#define PART_KEY(name,rva) static unsigned char name(void *self,void *key){ \
    if(parts_blocked())return 1; \
    return ((unsigned char (*)(void *,void *))(image+rva))(self,key); }
PART_KEY(part_d,0x3aeb00)
PART_KEY(part_enter,0x3aeb70)
PART_KEY(part_c,0x3aebf0)
PART_KEY(part_insert,0x3aec50)
PART_KEY(part_alt,0x3aecf0)
PART_KEY(part_rb,0x3aed80)
PART_KEY(part_zoom,0x3aee30)
#undef PART_KEY
static void part_camera(unsigned char *camera,float dt,unsigned char flag){
    if(!parts_blocked()){
        ((void (*)(void *,float,unsigned char))(image+0x53d9f0))(camera,dt,flag);
        return;
    }
    // Native unfocused branch clears movement and zoom before integrating.
    unsigned char saved=camera[0x208];
    camera[0x208]=0;
    ((void (*)(void *,float,unsigned char))(image+0x53d9f0))(camera,dt,flag);
    camera[0x208]=saved;
}
static unsigned parts_sites(Fm5Site *s){
    static const struct {unsigned slot,native;void *hook;} hooks[]={
        {0x2255eb0,0x3aeb00,part_d},{0x225e4b0,0x3aeb70,part_enter},
        {0x22635b8,0x3aebf0,part_c},{0x2251348,0x3aec50,part_insert},
        {0x226a740,0x3aecf0,part_alt},{0x225b138,0x3aed80,part_rb},
        {0x224eac8,0x3aee30,part_zoom},{0x2269dc0,0x3aee30,part_zoom},
        {0x22b1b10,0x53d9f0,part_camera}};
    unsigned n=0;
    for(;n<ARRAY_COUNT(hooks);n++){
        s[n]=(Fm5Site){.rva=hooks[n].slot,.size=8};
        void *original=image+hooks[n].native;
        memory_copy(s[n].original,&original,8);
        memory_copy(s[n].replacement,&hooks[n].hook,8);
    }
    s[n]=(Fm5Site){.rva=0x8753f2,.size=12,.replacement={0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0}};
    for(unsigned i=0;i<12;i++)s[n].original[i]=0xcc;
    void *fn=parts_lod;
    memory_copy(s[n++].replacement+2,&fn,8);
    s[n]=(Fm5Site){.rva=0x875541,.size=5,.original={0xe8,0xaa,0xe2,0xff,0xff},.replacement={0xe8}};
    int offset=0x8753f2-0x875546;
    memory_copy(s[n++].replacement+1,&offset,4);
    return n;
}

#define PART_VIS(key) " Visibility=\"{Binding " key ", Converter={StaticResource BoolVisConverter}}\""
#define PART_LABEL(label,color) "<TextBlock VerticalAlignment=\"Center\" Margin=\"20,0,0,0\" Style=\"{StaticResource InfoPanelItemHeaderLightTextBlockStyle}\" FontSize=\"26\" Foreground=\"" color "\" Text=\"" label "\"/>"
#define PART_ITEM(id,label) \
    "<Grid Height=\"50\" Margin=\"0,1\" Background=\"#F0191D22\"" PART_VIS("EoHas" #id) ">" \
    PART_LABEL(label,"White") \
    "<Grid Background=\"#FFF4F4F4\"" PART_VIS("EoSelected" #id) ">" PART_LABEL(label,"#FF14171C") "</Grid>" \
    "<Grid Width=\"26\" Height=\"26\" HorizontalAlignment=\"Right\" Margin=\"0,0,20,0\" Background=\"{StaticResource DarkestGrayBrush}\">" \
    "<Rectangle Width=\"14\" Height=\"14\" Fill=\"{StaticResource LightestGrayBrush}\"" PART_VIS("EoOpen" #id) "/></Grid></Grid>"
static void parts_overlay(Writer *w){
    put(w,"<Grid Width=\"{StaticResource MaxSceneWidth}\" Height=\"{StaticResource MaxSceneHeight}\" Background=\"#66000000\" IsHitTestVisible=\"False\"" PART_VIS("EoParts") ">"
        "<Viewbox StretchDirection=\"DownOnly\" Margin=\"0,75,0,110\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">"
        "<StackPanel Width=\"520\"><Grid Height=\"60\" Background=\"#FFB71925\">" PART_LABEL("@EO:vehicleParts@","White") "</Grid>"
        PHOTO_PARTS(PART_ITEM)
        "</StackPanel></Viewbox>"
        "<Grid VerticalAlignment=\"Bottom\" Height=\"{StaticResource SceneFooterHeight}\">"
        "<Rectangle Style=\"{StaticResource FullScreenFooterBackgroundStyle}\"/>"
        "<local:ControllerButtonPanel StartPadding=\"95\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Right\" Layout=\"RightToLeft\">"
        "<local:ControllerButtonControl Button=\"A\" Description=\"@EO:toggle@\"/>"
        "<local:ControllerButtonControl Button=\"B\" Description=\"@EO:back@\"/>"
        "<local:ControllerButtonControl Button=\"X\" Description=\"@EO:reset@\"/>"
        "</local:ControllerButtonPanel></Grid></Grid>");
}
#undef PART_ITEM
#undef PART_LABEL
#undef PART_VIS

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) unsigned Fm5TestPartsInput(unsigned pressed){
    if(pressed==0x10000){
        parts_end();
        parts.previous=0xffff;
        parts.mask=65;parts.initial=parts.current=64;parts.prompt=1;
    }else parts_input(parts_edges(pressed,1),pressed,1000,NULL);
    return parts.current | (parts.row<<20) | (parts.open<<28) | (part_value(1)<<29);
}
#endif
