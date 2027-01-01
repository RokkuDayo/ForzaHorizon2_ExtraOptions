// FH2FF Weather Control: Extra Options' Weather Control plugin (fh2/plugins/weather-control) for Forza Horizon 2
// Presents Fast & Furious, the 27 Jul 2015 exe. Pause-menu UI adapted from Extra Options' native UI hooks;
// clock/weather implementation by Pantsedit (Set Time & Weather FH2); see CREDITS.md and LICENSE (GPL-3.0).
//
// What's FH2's and what's Fast & Furious's own here:
//  - Y in the free-roam pause menu opens a standalone page (Time of Day Lock, Locked Hour, Weather), a VideoOptions
//    page (factory game+0xB4B830) with its own URI, Anthem\EO_WeatherControl_<language>, as in FH2.
//  - FH2 serves that page's XAML from the plugin's media folder, which Extra Options mounts. Fast & Furious's Extra
//    Options mounts no plugin media, so the pages are in this DLL instead: the game's XAML loader (game+0x1712BA0)
//    opens a page's file with game+0x1714B90(reader), called at game+0x1712C56; that call is redirected, and for our
//    URI, when no file was found, the page is handed to the reader as the game's own resource (made with
//    game+0x16858E0, the game's resource maker) at reader+0x38, where the loader looks for it. Every other file is
//    the game's (or another mod's) as it was loaded. Extra Options' own XAML hook (the LoadComponent call at
//    game+0x1712D47) is a different call; it leaves pages marked EO:StandaloneOptionsPage alone.
//  - FH2 runs the startup recovery check from Extra Options' vehicle callback, which Fast & Furious's Extra Options
//    doesn't have: it runs from the clock hook instead (the world update), with the same conditions read from the game.
#include "fh2_plugin.h"
#include "config.h"
#include "clock_hold.h"
#include "weather_hold.h"
#include "settings_page.h"
#include "entry_hook.h"
#include "translations.h"
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>

enum {
    FF_IMAGE_SIZE = 0x3a89000,
    DELETE_OBJECT = 0x25ed30,        // FH2 0x257730
    TEXT_TABLES = 0x36cc1b0,         // FH2 0x3662990: the language
    CONTROLLERS = 0x36c6fd8,         // FH2 0x365d7c8 (CControllerManager, vtable below)
    CONTROLLERS_VTABLE = 0x2ec25d8,  // FH2 0x2e7a2e8
    CURRENT_PAD = 0xb8a8,            // FH2 +0xab28
    PAD_STRIDE = 0x1480,             // FH2 0x1300
    CONTEXT_HOLDER = 0x352b3b0,      // FH2 0x34c0f40
    EVENT_CONTEXT = 0x219530,        // FH2 0x2129a0
    FOOTER_BUTTON = 0xb643e0,        // FH2 0xb2aae0
    CHILDREN = 0x14cfc90,            // FH2 0x14a8e60
    FOOTER = 0xd44610,               // FH2 0xced910
    GET_VALUE = 0x1608370,           // FH2 0x15e0f10
    ATTACHED_KEY = 0x354ed60,        // FH2 0x34e2ce8
    FOOTER_KEY = 0xb68300,           // FH2 0xb2e040
    DESCRIPTION_KEY = 0x354ed38,     // FH2 0x34e2c18
    MAKE_STRING = 0x1425a40,         // FH2 0x13fe8e0
    FOOTER_CLEAR = 0xb96340,
    FOOTER_LABEL = 0xb39a50,         // FH2 0xb00010
    SET_VALUE = 0x161fea0,           // FH2 0x15f8a70
    VISIBILITY = 0x370dfd0,          // FH2 0x36a47b0
    OPACITY = 0x370f228,             // FH2 0x36a5a08
    BOX_FLOAT = 0x33c350,            // FH2 0x336ac0
    BOX_INT = 0x33c2a0,              // FH2 0x336a10
    FIND_NAME = 0xc923d0,            // FH2 0xc63120
    VIDEO_OPTIONS_FACTORY = 0xb4b830,// FH2 0xb11e30
    VIDEO_OPTIONS_VTABLE = 0x2ea78c8,// FH2 0x2e60370
    ASSIGN_WSTRING = 0x233550,       // FH2 0x22c570
    SCREENS = 0x143a000,             // FH2 0x1412fe0
    PAUSE_INIT_SLOT = 0x2e5b960,     // FH2 0x2e14310 (PauseMenuTiled)
    PAUSE_UPDATE_SLOT = 0x2e5b9a0,   // FH2 0x2e14350
    VIDEO_RESET_SLOT = 0x2ea7e58,    // FH2 0x2e60900 (VideoOptions)
    SESSION = 0x3541e68,             // FH2 0x34d6348
    SESSION_ONLINE = 0xa63e00,       // FH2 0xa2c920
    PLAYER_MANAGER = 0x3515e60,      // FH2 0x34aba60
    PRESENTATIONS = 0x35b8d08,       // FH2 0x354f4f8
    PRESENTATION = 0xfc09c0,         // FH2 0xf9ae70
    OPEN_FILE_CALL = 0x1712c56,      // Fast & Furious's own: UIRenderer's XAML loader (its vtable slot 0x1d8,
    OPEN_FILE = 0x1714b90,           //   game+0x1712ba0) reads the file with this (reader)
    BUILD_PATH_CALL = 0x1714bc0,     // ...which joins the renderer's base folder and the page's URI ("%ws\\%ws")
    BUILD_PATH = 0x1710130,          //   into a string object (its text at +0x28) with this
    MAKE_RESOURCE = 0x16858e0,
    RESOURCE_VTABLE = 0x2f6f1f8,
};

typedef void (*Action)(void *);
static unsigned char *game;
static void (*context_log)(const char *);
static int logging;
static Action pause_init_next,pause_update_next,reset_next;
static void (*open_file_next)(void *reader);
static void **(*build_path_next)(void **out,void *base,void *uri);
#ifdef EO_RUNTIME_DIAGNOSTICS
static volatile LONG open_file_calls;
#endif
// The page the path builder just matched, on the thread that's reading it (the file read runs right after).
static const void *volatile pending_page;
static volatile DWORD pending_thread;
#ifdef EO_RUNTIME_DIAGNOSTICS
static volatile ULONGLONG requested_at;  // open_menu's time: every path seen in the next 10 s is logged
#endif
static wchar_t ini_path[MAX_PATH];
static void *pause_page,*controller_seen,*weather_page;
static int pressed=1,ready;
static float recovery_seconds;
static void *recovery_clock;
static void *hidden_pause,*pause_visibility,*pause_opacity;
// Global_Transitions.xaml uses 0.2 s for its native element transitions.
static int pause_fade;
static ULONGLONG pause_fade_at;
static float pause_alpha,pause_fade_from,pause_saved_alpha;
typedef struct {const wchar_t *name;unsigned mask;int id;} Binding;
enum {Y_BUTTON=3, RIGHT_STICK=11};
static const Binding choices[]={
    {L"Y",0x8000,Y_BUTTON},{L"RightStick",0x80,RIGHT_STICK},
    {L"None",0,-1},{L"A",0x1000,0},{L"B",0x2000,1},{L"X",0x4000,2},{L"View",0x20,5}
};
static const Binding *primary=choices,*secondary=choices+1,*active=choices;
static unsigned keyboard;
static ULONGLONG milliseconds(void){return GetTickCount64();}

// Into Extra Options' log (FH2FF_ExtraOptions.log) while [Logging] Enabled=1 (FH2 writes its own file); the
// start-up result always.
static void log_line(const char *text){if(logging && context_log)context_log(text);}
static void log_always(const char *text){if(context_log)context_log(text);}
#ifdef EO_RUNTIME_DIAGNOSTICS
static void log_wide(const char *label,const wchar_t *text){
    if(!logging || !context_log)return;
    char line[600];
    snprintf(line,sizeof line,"%s%ls\r\n",label,text?text:L"(none)");
    context_log(line);
}
#endif
static void release_ui(void *p){
    if(p && InterlockedDecrement((volatile LONG *)((unsigned char *)p+0x10))==0)
        ((Action)(game+DELETE_OBJECT))(p);
}
static const Translation *language(void){
    unsigned char *manager=*(void **)(game+TEXT_TABLES);
    if(manager){
        const unsigned char *name=manager+0x30;
        size_t count=*(const size_t *)(name+16),cap=*(const size_t *)(name+24);
        if(cap==15 && count>=2 && count<=3 && !name[count]){
            for(unsigned i=0;i<sizeof(translations)/sizeof(*translations);++i)
                if(!_stricmp((const char *)name,translations[i].code))return &translations[i];
        }
    }
    return &translations[0];
}
static int focused(void){
    DWORD id=0;HWND window=GetForegroundWindow();
    if(window)GetWindowThreadProcessId(window,&id);
    return id==GetCurrentProcessId();
}
static unsigned buttons(void **selected){
    *selected=NULL;
    unsigned char *manager=*(void **)(game+CONTROLLERS);
    if(!manager || *(void **)manager!=game+CONTROLLERS_VTABLE)return 0;
    unsigned char *pad=*(void **)(manager+CURRENT_PAD);
    uintptr_t first=(uintptr_t)manager+0x10,current=(uintptr_t)pad;
    if(current<first || current>=first+8*PAD_STRIDE || (current-first)%PAD_STRIDE || pad[4]!=1)return 0;
    *selected=pad;return *(unsigned short *)(pad+0xc0);
}
typedef struct {void *object,*counter;} Shared;
static void release_shared(Shared *s){
    if(s->counter && InterlockedDecrement((volatile LONG *)((unsigned char *)s->counter+8))==0){
        ((Action)(*(void ***)s->counter)[0])(s->counter);
        if(InterlockedDecrement((volatile LONG *)((unsigned char *)s->counter+12))==0)
            ((Action)(*(void ***)s->counter)[1])(s->counter);
    }
}
static int free_roam_context(void){
    void *manager=*(void **)(game+CONTEXT_HOLDER);
    if(!manager)return 0;
    Shared context={0};
    ((void *(*)(void *,void *))(game+EVENT_CONTEXT))(manager,&context);
    int mode=context.object?*(int *)((unsigned char *)context.object+0x60):-1;
    release_shared(&context);
    return mode==2;
}
static int available(void *page){
    unsigned char *p=page;
    void *behavior=p?*(void **)(p+0x310):NULL;
    if(!ready || !behavior || !*((unsigned char *)behavior+0x78) || *(void **)(p+0x2a0))return 0;
    return free_roam_context();
}

static void move_last(void *panel,int footer){
    void *button=((void *(*)(void *,int))(game+FOOTER_BUTTON))(panel,footer);
    unsigned char *children=((void *(*)(void *))(game+CHILDREN))(panel);
    if(!button || !children)return;
    void *list=children+0x30;void **methods=*(void ***)list;
    int count=((int (*)(void *))methods[0x48/8])(list);
    void **items=*(void ***)(children+0x70);
    if(!items || count<2 || count>64 || items[count-1]==button)return;
    int found=0;for(int i=0;i<count;++i)if(items[i]==button){found=1;break;}
    if(!found)return;
    InterlockedIncrement((volatile LONG *)((unsigned char *)button+0x10));
    ((void (*)(void *,void *))methods[0x18/8])(list,button);
    if(((int (*)(void *))methods[0x48/8])(list)==count-1)
        ((void (*)(void *,void *))methods[0])(list,button);
    release_ui(button);
}
static int own_prompt(void *panel,int footer){
    void *button=((void *(*)(void *,int))(game+FOOTER_BUTTON))(panel,footer);
    if(button){
        void *attached=NULL,*description=NULL;
        ((void **(*)(void *,void **,void *))(game+GET_VALUE))
            (button,&attached,*(void **)(game+ATTACHED_KEY));
        int xaml=attached && *((unsigned char *)attached+0x28);release_ui(attached);
        void *key=xaml?((void *(*)(int))(game+FOOTER_KEY))(footer):*(void **)(game+DESCRIPTION_KEY);
        ((void **(*)(void *,void **,void *))(game+GET_VALUE))(xaml?panel:button,&description,key);
        const wchar_t *text=description?*(const wchar_t **)((unsigned char *)description+0x28):NULL;
        int own=text&&!wcscmp(text,language()->prompt);release_ui(description);
        return own;
    }
    return 0;
}
static void prompt(void *page){
    if(!primary->mask)return;
    // FH2FF's pause footer at +0xdf1955 sets Game Party on Y when both
    // flags are set, and clears Y otherwise. Follow the native update.
    unsigned char *p=page;
    int party=primary->id==Y_BUTTON && p[0x48f] && p[0x48e];
    const Binding *next=party?secondary:primary;
    if(active!=next){
        active=next;
        // Don't count a stick/button already held during the handoff.
        pressed=1;
    }
    void *panel=((void *(*)(void *))(game+FOOTER))(page);
    if(!panel)return;
    // Never clear a native prompt that replaced ours.
    const Binding *other=party?primary:secondary;
    if(primary->id==Y_BUTTON && other->mask && other!=active && own_prompt(panel,other->id))
        ((void (*)(void *,int))(game+FOOTER_CLEAR))(panel,other->id);
    if(!active->mask)return;
    int footer=active->id;
    if(own_prompt(panel,footer)){move_last(panel,footer);return;}
    void *label=NULL;
    ((void **(*)(void **,const wchar_t *))(game+MAKE_STRING))(&label,language()->prompt);
    if(label)((void (*)(void *,int,void **))(game+FOOTER_LABEL))(panel,footer,&label);
    move_last(panel,footer);
}
// UIPage is a native controller; LayoutRoot is its rendered visual. Hide that
// named element, retaining its exact visibility until the separate modal closes.
static void visual_value(void *visual,unsigned key,void *value){
    if(value && *(void **)(game+key))
        ((void (*)(void *,void *,void *))(game+SET_VALUE))(visual,*(void **)(game+key),value);
}
static void restore_pause(void){
    if(hidden_pause){
        visual_value(hidden_pause,VISIBILITY,pause_visibility);
        visual_value(hidden_pause,OPACITY,pause_opacity);
        release_ui(pause_visibility);release_ui(pause_opacity);release_ui(hidden_pause);
    }
    hidden_pause=pause_visibility=pause_opacity=NULL;
    pause_fade=0;
}
static void set_pause_alpha(float value){
    void *boxed=NULL;
    ((void **(*)(void **,const float *))(game+BOX_FLOAT))(&boxed,&value);
    if(boxed){visual_value(hidden_pause,OPACITY,boxed);release_ui(boxed);pause_alpha=value;}
}
static void fade_pause(int direction){
    pause_fade=direction;pause_fade_from=pause_alpha;pause_fade_at=milliseconds();
}
static void return_pause(void){
    if(!hidden_pause)return;
    visual_value(hidden_pause,VISIBILITY,pause_visibility);
    fade_pause(2);
}
static void tick_pause_fade(void){
    if(!hidden_pause || !pause_fade)return;
    ULONGLONG elapsed=milliseconds()-pause_fade_at;
    float progress=elapsed>=200?1.0f:(float)elapsed/200.0f;
    float target=pause_fade==1?0.0f:pause_saved_alpha;
    set_pause_alpha(pause_fade_from+(target-pause_fade_from)*progress);
    if(progress<1.0f)return;
    if(pause_fade==2){restore_pause();return;}
    void *boxed=NULL;int collapsed=2;
    ((void **(*)(void **,const int *))(game+BOX_INT))(&boxed,&collapsed);
    if(boxed){visual_value(hidden_pause,VISIBILITY,boxed);release_ui(boxed);}
    pause_fade=0;
}
static void hide_pause(void *page){
    if(hidden_pause){if(pause_fade==2)fade_pause(1);return;}
    void *name=NULL;
    ((void **(*)(void **,const wchar_t *))(game+MAKE_STRING))(&name,L"LayoutRoot");
    if(!name)return;
    void *root=((void *(*)(void **,void *))(game+FIND_NAME))(&name,page);
    void *key=*(void **)(game+VISIBILITY),*alpha=*(void **)(game+OPACITY);
    if(!root || !key || !alpha){log_line("WEATHER CONTROL: pause visual/properties unavailable.\r\n");return;}
    void *before=NULL,*opacity=NULL;
    ((void **(*)(void *,void **,void *))(game+GET_VALUE))(root,&before,key);
    ((void **(*)(void *,void **,void *))(game+GET_VALUE))(root,&opacity,alpha);
    // Unset properties have no boxed local value. They still need hiding.
    int visible=0;float opaque=1.0f;
    if(!before)((void **(*)(void **,const int *))(game+BOX_INT))(&before,&visible);
    if(!opacity)((void **(*)(void **,const float *))(game+BOX_FLOAT))(&opacity,&opaque);
    if(before && opacity){
        InterlockedIncrement((volatile LONG *)((unsigned char *)root+0x10));
        hidden_pause=root;pause_visibility=before;pause_opacity=opacity;
        pause_saved_alpha=*(float *)((unsigned char *)opacity+0x28);
        pause_alpha=pause_saved_alpha;fade_pause(1);
    }else{release_ui(before);release_ui(opacity);}
}
static void open_menu(void *page){
    if(!available(page))return;
    void *dialog=NULL;
    // Native VideoOptions factory: retains its normal input, focus and close lifecycle.
    ((void **(*)(void **))(game+VIDEO_OPTIONS_FACTORY))(&dialog);
    if(!dialog){log_line("WEATHER CONTROL: the VideoOptions factory made no page.\r\n");return;}
    if(*(void **)dialog!=game+VIDEO_OPTIONS_VTABLE){
        log_line("WEATHER CONTROL: the factory's page isn't a VideoOptions; not opened.\r\n");
        release_ui(dialog);return;
    }
    wchar_t path[96];
    swprintf(path,96,L"Anthem\\EO_WeatherControl_%hs",language()->code);
    // UIPage's descriptor is at +228 (its URI at +0x250). Only this instance gets the custom URI.
    // Assign through native std::wstring so ownership/capacity remain correct.
    ((void *(*)(void *,const wchar_t *,size_t))(game+ASSIGN_WSTRING))
        ((unsigned char *)dialog+0x250,path,wcslen(path));
#ifdef EO_RUNTIME_DIAGNOSTICS
    {
        const unsigned char *uri=(const unsigned char *)dialog+0x250;  // std::wstring: SSO below 8 characters
        const wchar_t *text=*(const size_t *)(uri+0x18)>=8?*(const wchar_t *const *)uri:(const wchar_t *)uri;
        log_wide("WEATHER CONTROL: page URI set to ",text);
    }
#endif
    weather_page=dialog;
#ifdef EO_RUNTIME_DIAGNOSTICS
    requested_at=GetTickCount64();
    LONG calls=open_file_calls;
#endif
    void *screens=((void *(*)(void))(game+SCREENS))();
    if(screens)((void (*)(void *,void *,void *))(*(void ***)screens)[0x1d8/8])(screens,page,dialog);
    else{weather_page=NULL;log_line("WEATHER CONTROL: no screen manager; not opened.\r\n");}
    void *child=*(void **)((unsigned char *)page+0x2a0);
#ifdef EO_RUNTIME_DIAGNOSTICS
    if(logging){
        char line[200];
        snprintf(line,sizeof line,"WEATHER CONTROL: pushed; the pause menu's child is %s; %ld file reads during the push.\r\n",
                 child==dialog?"our page":child?"another page":"none",(long)(open_file_calls-calls));
        log_line(line);
    }
#endif
    if(weather_page && child==dialog)hide_pause(page);
    release_ui(dialog);
#ifdef EO_RUNTIME_DIAGNOSTICS
    log_line("WEATHER CONTROL: native standalone time/weather page requested.\r\n");
#endif
}
static void sample_input(void *page,int initial){
    void *selected=NULL;unsigned state=buttons(&selected);
    int down=(state&active->mask)!=0;
    down=down || (keyboard && (GetAsyncKeyState((int)keyboard)&0x8000));
    int focus=focused();
    if(!initial && pause_page==page && selected==controller_seen && !pressed && down && focus)
        open_menu(page);
    pause_page=page;controller_seen=selected;pressed=!focus || down;
}
static void pause_init(void *page){
    restore_pause();pause_init_next(page);weather_page=NULL;
    sample_input(page,1);
    if(available(page))prompt(page);
}
static void pause_update(void *page){
    pause_update_next(page);
    if(weather_page && *(void **)((unsigned char *)page+0x2a0)!=weather_page){
#ifdef EO_RUNTIME_DIAGNOSTICS
        log_line("WEATHER CONTROL: the page is gone from the pause menu; pause menu shown again.\r\n");
#endif
        return_pause();weather_page=NULL;
    }
    if(weather_page && !hidden_pause)hide_pause(page);
    tick_pause_fade();
    if(available(page))prompt(page);
    sample_input(page,0);
}
static void reset(void *page){
    if(page!=weather_page){reset_next(page);return;}
    config_set_enabled(0);config_set_hour(12);config_set_weather(WEATHER_DYNAMIC);
    settings_page_refresh(page);
}
static int patch_slot(unsigned rva,void *before,void *after){
    void **slot=(void **)(game+rva);DWORD old,unused;
    if(*slot!=before || !VirtualProtect(slot,8,PAGE_READWRITE,&old))return 0;
    *slot=after;VirtualProtect(slot,8,old,&unused);return 1;
}

// ---- the page's XAML, from this DLL ----
// The reader (the loader's, at rsp+0x40): +0x28 the renderer's base folder (wide), +0x30 the page's URI object,
// +0x38 the resource read, or NULL. The joined path is only seen by the path builder, just before the read.
static const Translation *page_for(const wchar_t *path){
    // The game lowercases the path it builds (game:\media\ui\scenes\anthem\eo_weathercontrol_en.xaml): case-blind.
    static const wchar_t marker[]=L"eo_weathercontrol_";
    const size_t m=ARRAYSIZE(marker)-1;
    const wchar_t *at=NULL;
    for(const wchar_t *p=path;p && *p && !at;++p){
        size_t k=0;
        while(k<m && p[k] && towlower(p[k])==marker[k])++k;
        if(k==m)at=p+m;
    }
    if(!at)return NULL;
    for(unsigned i=0;i<sizeof(translations)/sizeof(*translations);++i){
        size_t n=strlen(translations[i].code),k=0;
        while(k<n && at[k] && towlower(at[k])==(wchar_t)tolower((unsigned char)translations[i].code[k]))++k;
        if(k==n && (!at[n] || at[n]==L'.' || at[n]==L'\\' || at[n]==L'/'))return &translations[i];
    }
    return NULL;
}
static void **build_path(void **out,void *base,void *uri){
    void **result=build_path_next(out,base,uri);
    const unsigned char *made=out?*out:NULL;
    const wchar_t *path=made?*(const wchar_t *const *)(made+0x28):NULL;
    const Translation *page=page_for(path);
    pending_page=page;pending_thread=GetCurrentThreadId();
#ifdef EO_RUNTIME_DIAGNOSTICS
    if(page || GetTickCount64()-requested_at<10000)log_wide(page?"WEATHER CONTROL: loader path (ours): ":"WEATHER CONTROL: loader path: ",path);
#endif
    return result;
}
static void open_file(void *reader){
#ifdef EO_RUNTIME_DIAGNOSTICS
    InterlockedIncrement(&open_file_calls);
#endif
    open_file_next(reader);
    const Translation *page=pending_thread==GetCurrentThreadId()?(const Translation *)pending_page:NULL;
    pending_page=NULL;
    if(!page)return;
    unsigned char *r=reader;
    void **resource=(void **)(r+0x38);
    if(*resource){log_line("WEATHER CONTROL: a file was found for the page's path; the game's file is used.\r\n");return;}
    void *made=NULL;
    ((void **(*)(void **,unsigned))(game+MAKE_RESOURCE))(&made,(unsigned)page->page_length);
    unsigned char *bytes=made?*(unsigned char **)((unsigned char *)made+0x28):NULL;
    if(!made || !bytes || *(void **)made!=game+RESOURCE_VTABLE){
        log_line("WEATHER CONTROL: the game's resource maker failed; no page.\r\n");
        release_ui(made);return;
    }
    memcpy(bytes,page->page,page->page_length);
    *resource=made;  // the reader's reference, as the game's own read leaves it
#ifdef EO_RUNTIME_DIAGNOSTICS
    if(logging){
        char line[160];
        snprintf(line,sizeof line,"WEATHER CONTROL: page served (%s, %u bytes).\r\n",page->code,(unsigned)page->page_length);
        log_line(line);
    }
#endif
}

static int install_menu(void){
    pause_init_next=*(Action *)(game+PAUSE_INIT_SLOT);
    pause_update_next=*(Action *)(game+PAUSE_UPDATE_SLOT);
    reset_next=*(Action *)(game+VIDEO_RESET_SLOT);
    if(!pause_init_next || !pause_update_next || !reset_next)return 0;
    open_file_next=(void (*)(void *))call_hook_install(game,FF_IMAGE_SIZE,OPEN_FILE_CALL,(void *)open_file);
    build_path_next=open_file_next?(void **(*)(void **,void *,void *))call_hook_install(game,FF_IMAGE_SIZE,BUILD_PATH_CALL,(void *)build_path):NULL;
    if(!open_file_next || !build_path_next){log_always("WEATHER CONTROL: the page loader couldn't be hooked; no pause-menu page.\r\n");return 0;}
    if(!patch_slot(PAUSE_INIT_SLOT,(void *)pause_init_next,pause_init))return 0;
    if(!patch_slot(PAUSE_UPDATE_SLOT,(void *)pause_update_next,pause_update)){
        patch_slot(PAUSE_INIT_SLOT,pause_init,(void *)pause_init_next);return 0;
    }
    if(!patch_slot(VIDEO_RESET_SLOT,(void *)reset_next,reset)){
        patch_slot(PAUSE_UPDATE_SLOT,pause_update,(void *)pause_update_next);
        patch_slot(PAUSE_INIT_SLOT,pause_init,(void *)pause_init_next);return 0;
    }
    return 1;
}
static const Binding *read_binding(const wchar_t *key,const Binding *fallback){
    wchar_t value[32];
    GetPrivateProfileStringW(L"Bindings",key,fallback->name,value,32,ini_path);
    for(unsigned i=0;i<sizeof(choices)/sizeof(*choices);++i)
        if(!_wcsicmp(value,choices[i].name))return choices+i;
    log_line("WEATHER CONTROL: invalid controller binding; using default.\r\n");
    return fallback;
}
static void load_binding(void){
    active=primary=read_binding(L"ChangeTimeXbox",choices);
    secondary=read_binding(L"ChangeTimeXboxSecondary",choices+1);
    if(secondary->id==Y_BUTTON)secondary=choices+1;
    int key=GetPrivateProfileIntW(L"Bindings",L"ChangeTimeKeyboard",0,ini_path);
    keyboard=key>=0 && key<=255?(unsigned)key:0;
}
// The code the page loader hook and the slots need, checked before anything is changed.
static int code_matches(void){
    static const struct {unsigned rva;const char *bytes;unsigned length;} code[]={
        {FOOTER_CLEAR,"\x40\x53\x56\x57\x48\x83\xec\x20\x8b\xf2\x48\x8b",12},
        {0xdf1955,"\x80\xbe\x8f\x04\x00\x00\x00",7},
        {0xdf1962,"\x80\xbe\x8e\x04\x00\x00\x00",7},
        {OPEN_FILE_CALL-5,"\x48\x8d\x4c\x24\x40\xe8",6},  // lea rcx,[rsp+0x40] / call OPEN_FILE
        {OPEN_FILE,"\x40\x55\x53\x56\x57\x41\x56\x41\x57\x48\x8d\x6c\x24",13},
        {OPEN_FILE+0x21,"\x4c\x8b\x41\x30\x48\x8b\x51\x28\x48\x8d\x8d\xb8\x00\x00\x00\xe8",16},  // base, URI, out; call BUILD_PATH
        {OPEN_FILE+0x36,"\x48\x8b\x85\xb8\x00\x00\x00\x4c\x8b\x48\x28",11},  // the path's text at +0x28
        {BUILD_PATH,"\x48\x89\x4c\x24\x08\x55\x56\x57\x41\x56\x41\x57",12},
        {MAKE_RESOURCE,"\x40\x57\x48\x83\xec\x30\x48\xc7\x44\x24\x28\xfe\xff\xff",14},
        {MAKE_RESOURCE+0x67,"\x48\x89\x43\x28",4},        // mov [rbx+0x28],rax: the bytes
        {VIDEO_OPTIONS_FACTORY,"\x48\x89\x4c\x24\x08\x57\x48\x81\xec\xa0\x00\x00\x00",13},
        {VIDEO_OPTIONS_FACTORY+0x42,"\x48\x81\xc1\x28\x02\x00\x00",7},  // add rcx,0x228: the descriptor
        {ASSIGN_WSTRING,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xec\x20",15},
    };
    for(unsigned i=0;i<ARRAYSIZE(code);++i)
        if(memcmp(game+code[i].rva,code[i].bytes,code[i].length)){
            char line[160];
            snprintf(line,sizeof line,"WEATHER CONTROL: unexpected game code at game+0x%x; no pause-menu page.\r\n",code[i].rva);
            log_always(line);return 0;
        }
    // The call reaches the loader's file read (or another mod's redirect, which then calls it): only the game's
    // own target is checked when it's still the game's.
    int32_t rel;memcpy(&rel,game+OPEN_FILE_CALL+1,4);
    int32_t made;memcpy(&made,game+MAKE_RESOURCE+0x56,4);  // lea rax,[RESOURCE_VTABLE]
    uintptr_t target=(uintptr_t)game+OPEN_FILE_CALL+5+rel;
    int ours=target>=(uintptr_t)game && target<(uintptr_t)game+FF_IMAGE_SIZE;
    int32_t built;memcpy(&built,game+BUILD_PATH_CALL+1,4);
    uintptr_t builder=(uintptr_t)game+BUILD_PATH_CALL+5+built;
    int other_builder=builder>=(uintptr_t)game && builder<(uintptr_t)game+FF_IMAGE_SIZE && builder!=(uintptr_t)game+BUILD_PATH;
    if((ours && target!=(uintptr_t)game+OPEN_FILE) || other_builder || memcmp(game+MAKE_RESOURCE+0x53,"\x48\x8d\x05",3) ||
       (uint32_t)(MAKE_RESOURCE+0x5a+made)!=RESOURCE_VTABLE){
        log_always("WEATHER CONTROL: the page loader isn't the 27 Jul 2015 exe's; no pause-menu page.\r\n");return 0;
    }
    return 1;
}

static void recovery_tick(unsigned char *tod,float delta);

__declspec(dllexport) BOOL WINAPI FH2PluginInitialize(const FH2PluginContext *ctx){
    if(!ctx || ctx->size<sizeof(*ctx) || ctx->api_version<1 || !ctx->plugins_directory ||
       !ctx->game_image || ctx->game_image_size!=FF_IMAGE_SIZE)return FALSE;
    game=ctx->game_image;context_log=ctx->log_utf8;
    if(swprintf(ini_path,MAX_PATH,L"%ls\\FH2FFWeatherControl.ini",ctx->plugins_directory)<0)return FALSE;
    logging=GetPrivateProfileIntW(L"Logging",L"Enabled",0,ini_path)!=0;
    if(!clock_hold_verify(game,ctx->game_image_size,log_always) ||
       !weather_hold_verify(game,ctx->game_image_size,log_always) ||
       !settings_page_verify(game,ctx->game_image_size,log_always) || !code_matches())return FALSE;
    config_load(ini_path,log_line);config_load_weather();load_binding();
    // Once native properties are linked, keep this DLL resident even if a later
    // hook is refused. No dangling callbacks into an unloaded module.
    if(!settings_page_install(game,ctx->game_image_size,log_line,NULL,1))return TRUE;
    int weather=weather_hold_init(game,ctx->game_image_size,log_line);
    clock_hold_set_tick(recovery_tick);
    int clock=weather && clock_hold_install(game,ctx->game_image_size,log_line);
    ready=clock && install_menu();
    log_always(ready?"WEATHER CONTROL: 1.0.9 ready.\r\n":
                     "WEATHER CONTROL: UI or clock hook refused; standalone menu unavailable.\r\n");
    return TRUE;
}

// ---- the startup recovery (FH2: from the vehicle callback; here from the clock hook, on the world update) ----
static void reset_startup_recovery(void){
    recovery_seconds=0;recovery_clock=NULL;
    if(weather_hold_recovery_pending())weather_hold_allow_recovery(NULL);
}
// Extra Options' FH2 input_enabled: a connected pad, the window focused, gameplay input (the current input
// context's permissions), and a driving presentation (3, 4, 6, 9 or 12; FH2's autodrive_game_can_drive).
static int input_enabled(void){
    void *selected=NULL;buttons(&selected);
    if(!selected || !focused())return 0;
    struct {void *proxy,**blocks;size_t capacity,start,count;} q;
    memcpy(&q,(unsigned char *)selected+0x38,sizeof q);
    if(!q.count || !q.blocks || !q.capacity || q.capacity>4096 || (q.capacity&(q.capacity-1)) || q.count>q.capacity*2)return 0;
    unsigned char *block=q.blocks[(q.start/2)&(q.capacity-1)];
    if(!block || !(*(unsigned *)(block+(q.start%2)*8+4)&1))return 0;
    unsigned char *services=*(unsigned char **)(game+PRESENTATIONS);
    unsigned char *presents=services?*(unsigned char **)(services+0x50):NULL;
    if(!presents || !*(void **)(presents+8))return 0;
    Shared p={0};
    ((void *(*)(void *,Shared *))(game+PRESENTATION))(presents,&p);
    int mode=p.object?*(int *)((unsigned char *)p.object+0x3cc):-1;
    release_shared(&p);
    return mode==3 || mode==4 || mode==6 || mode==9 || mode==12;
}
static void recovery_tick(unsigned char *tod,float delta){
    int clock_pending=config_recovery_requested();
    int check_weather=weather_hold_recovery_pending();
    if(!ready || (!clock_pending && !check_weather))return;
    int check_clock=clock_pending && !config_enabled();
    if(!check_clock && !check_weather){reset_startup_recovery();return;}
    void *session=*(void **)(game+SESSION);
    unsigned char *manager=*(void **)(game+PLAYER_MANAGER);
    unsigned char *simulation=manager?*(void **)(manager+0x48):NULL;
    if(!simulation || simulation[0x28] || !input_enabled() || !free_roam_context() || !session ||
       ((unsigned char (*)(void *,int))(game+SESSION_ONLINE))(session,1)){
        reset_startup_recovery();return;
    }
    unsigned char *world=*(void **)(simulation+0x98);
    unsigned char *clock=world?*(void **)(world+0x480):NULL;
    if(!clock || clock!=tod || clock[0x25] || clock[0x27] || clock[0x28]){
        reset_startup_recovery();return;
    }
    float speed=*(float *)(clock+0x18);
    if(!(speed>0.0f && speed<86400.0f) || !(delta>0 && delta<=0.25f)){
        reset_startup_recovery();return;
    }
    if(recovery_clock!=clock){reset_startup_recovery();recovery_clock=clock;}
    recovery_seconds+=delta;
    if(recovery_seconds<3.0f)return;
    // Same byte written by native global.start_time; no time/speed/save edits.
    if(check_clock){
        if(clock[0x24]){
            clock[0x24]=0;
            log_line("TIME LOCK: resumed stopped free-roam clock during startup check.\r\n");
        }
        config_recovery_complete();
    }
    if(check_weather)weather_hold_allow_recovery(clock);
    recovery_seconds=0;
}

BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID reserved){
    (void)reserved;if(reason==DLL_PROCESS_ATTACH)DisableThreadLibraryCalls(module);return TRUE;
}
