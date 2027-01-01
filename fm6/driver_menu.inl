#include "fm6/drivers.h"

static volatile LONG driver_selected;
static int driver_menu_ready;

// Save by media name so removing or reordering mods cannot select a different
// driver that happens to reuse the same numeric id.
static int driver_key(const char *key,const char *value,void *unused){
    (void)unused;
    if(!text_equal_ignore_case(key,"PlayerCharacter"))return 0;
    if(value)for(unsigned i=1;i<256;i++){
        if(fm6_drivers[i].enabled && text_equal_ignore_case(value,fm6_drivers[i].media)){
            driver_selected=(LONG)i;
            break;
        }
    }
    return 1;
}
static int driver_emit(IniOutput *out,void *ctx){
    int *done=ctx;
    if(*done)return 1;
    *done=1;
    unsigned id=(unsigned)driver_selected;
    return !id || (ini_string(out,"PlayerCharacter=") && ini_string(out,fm6_drivers[id].media) &&
                   ini_string(out,"\r\n"));
}
static void driver_save(unsigned id){
    int done=0;
    InterlockedExchange(&driver_selected,(LONG)id);
    if(!ingame_only(ini,driver_key,driver_emit,&done))
        log_append("FM6: failed to save driver choice.\r\n");
}

// Stock F806 starts the first two tiles at frames 11 and 13 (30 fps).
// Format from the frame number so rounding never accumulates across tiles.
static void driver_time(char *time,unsigned frame){
    unsigned ms=(frame*1000+15)/30;
    memory_copy(time,"0:0:00.000",11);
    for(int i=9;i>=4;i--){
        if(i==6)continue;
        time[i]='0'+ms%10;
        ms/=10;
    }
}
static size_t picker_layout(char *dst,size_t capacity,const char *src,size_t len){
    const char *panel=text_find(src,len,"<StackPanel x:Name=\"StackPanel_Menu\"");
    if(!panel || !fm6_driver_count)return 0;
    const char *female=text_find(panel,len-(panel-src),"<Button x:Name=\"FemaleButton\"");
    if(!female)return 0;
    const char *end=text_find(female,len-(female-src),"</Button>");
    if(!end)return 0;
    end+=9;
    const char *tail=text_find(end,len-(end-src),"</StackPanel>");
    if(!tail)return 0;
    tail+=13;
    size_t used=0;
#define PART(p,n) do{size_t amount=(n);if(amount>capacity-used)return 0;memory_copy(dst+used,(p),amount);used+=amount;}while(0)
#define WORD(s) PART(s,text_length(s))
    // Clone both opacity and translation tracks in TransitionIn and ContinueIn.
    // Retain the native keyframe types, StartOffsetY and easing spline.
    const char *cursor=src,*target;
    const char close[]="</DoubleAnimationUsingKeyFrames>";
    unsigned tracks=0;
    while((target=text_find(cursor,panel-cursor,"Storyboard.TargetName=\"FemaleButton\""))){
        const char *start=target;
        while(start>cursor && *start!='<')--start;
        const char *stop=text_find(target,panel-target,close);
        if(!stop || *start!='<')return 0;
        stop+=sizeof(close)-1;
        const char *name=target+sizeof("Storyboard.TargetName=\"")-1;
        const char *first=text_find(name,stop-name,"0:0:0.433");
        const char *last=first?text_find(first,stop-first,"0:0:0.633"):NULL;
        if(!last)return 0;
        PART(cursor,stop-cursor);
        cursor=stop;
        unsigned frame=15;
        for(unsigned i=1;i<256;i++){
            if(!fm6_drivers[i].enabled)continue;
            char time[11];
            PART(start,name-start);
            WORD(fm6_drivers[i].button);
            const char *after=name+sizeof("FemaleButton")-1;
            PART(after,first-after);
            driver_time(time,frame);
            WORD(time);
            PART(first+9,last-(first+9));
            driver_time(time,frame+6);
            WORD(time);
            PART(last+9,stop-(last+9));
            frame+=2;
        }
        ++tracks;
    }
    if(tracks!=4)return 0;
    PART(cursor,panel-cursor);
    if(fm6_driver_count>1)WORD("<ScrollViewer Margin=\"64,0,0,0\" HorizontalScrollBarVisibility=\"Hidden\" VerticalScrollBarVisibility=\"Disabled\" Focusable=\"False\">");
    PART(panel,end-panel);
    for(unsigned i=1;i<256;i++){
        const Fm6Driver *m=fm6_drivers+i;
        if(!m->enabled)continue;
        WORD("<Button x:Name=\"");WORD(m->button);
        WORD("\" Height=\"650\" Width=\"546\" Style=\"{StaticResource MainMenu_D_ButtonStyle}\" Margin=\"5,0\" RenderTransformOrigin=\"0.5,0.5\">"
             "<Button.RenderTransform><TransformGroup><ScaleTransform/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></Button.RenderTransform>"
             "<Grid><Grid.RowDefinitions><RowDefinition Height=\"Auto\"/><RowDefinition Height=\"*\"/><RowDefinition Height=\"Auto\"/></Grid.RowDefinitions>"
             "<Image Style=\"{StaticResource MMBgImageStyle}\" Source=\"/Textures/Data_Bound/MainMenu/DriverSelect_");
        WORD(m->portrait?m->media:"Male");
        WORD(".png\" Stretch=\"UniformToFill\"/><ContentControl Style=\"{StaticResource MMImageGradientContentControlStyle}\"/>"
             "<StackPanel><TextBlock Text=\"");
        // Keep labels literal, including XML punctuation and leading braces.
        const char *label=fm6_driver_label(i);
        if(*label=='{')WORD("{}");
        for(;*label;label++){
            if(*label=='&')WORD("&amp;");
            else if(*label=='<')WORD("&lt;");
            else if(*label=='>')WORD("&gt;");
            else if(*label=='"')WORD("&quot;");
            else PART(label,1);
        }
        WORD("\" Style=\"{StaticResource MainMenuBtnTitleTextBlockStyle}\"/></StackPanel></Grid></Button>");
    }
    PART(end,tail-end);
    if(fm6_driver_count>1)WORD("</ScrollViewer>");
    PART(tail,len-(tail-src));
#undef WORD
#undef PART
    return used;
}
