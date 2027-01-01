#include "shared/favorites.h"

// FM6's garage query supplies Garage.Id (the owned copy) and Data_Car.Id
// (ModelId). Catalog records share the CarRecord type but not the source.
static unsigned favorite_slot;
static unsigned favorite_profile(const RimString *s){
    const char *name=wheel_chars(s);
    return name && s->length>=9 && memory_equal(name,"Profile",7) &&
        name[7]>='0' && name[7]<='9' && name[8]=='_' ? name[7]-'0' : 0;
}
static unsigned favorite_query(Byte *manager){
    favorite_slot=favorite_profile((RimString *)(manager+0x30));
    return ((unsigned (*)(void *))(image+0x326c70))(manager);
}
static uintptr_t favorite_delete(Byte *manager,unsigned id){
    unsigned slot=favorite_profile((RimString *)(manager+0x10));
    uintptr_t result=((uintptr_t (*)(void *,unsigned))(image+0xa755b0))(manager,id);
    favorites_set((FavoriteCar){slot,id,0},0);
    return result;
}
static int favorite_field(void *row,const char *name){
    return ((int (*)(void *,const char *))(*(void ***)row)[7])(row,name);
}
static FavoriteCar favorite_key(Byte *row){
    if(row && *(void **)row==image+0x199c300){
        void **source=*(void ***)(row+0x40);
        if(source && *source==image+0x19a8a20)
            return (FavoriteCar){favorite_slot,(unsigned)favorite_field(row,"Id"),(unsigned)favorite_field(row,"ModelId")};
    }
    return (FavoriteCar){0};
}
static Property favorite_star;
static Link favorite_link;
static const char favorite_name[]="EoFavorite";
static void **favorite_get(void **out,Property *p,Byte *row){
    (void)p;
    Byte value=favorites_contains(favorite_key(row));
    return ((void **(*)(void **,Byte *))(image+0x34b164))(out,&value);
}
static int register_favorite(void){
    if(favorite_link.property)return 1;
    Byte *owner=image+0x1d64fe0; // CarRecord, as used by IsRecommended
    Link **head=(Link **)(owner+0x40);
    if(!memory_is_writable(head,8))return 0;
    void *boolean=((void *(*)(int))(image+0x4140e4))(0);
    typedef void *(*Ctor)(Property *,void *,const char *,void *,void *,void *,void *);
    ((Ctor)(image+0x2e19cc))(&favorite_star,owner,favorite_name,boolean,NULL,favorite_get,NULL);
    if(favorite_star.vtable!=image+0x1998728 || favorite_star.owner!=owner || favorite_star.getter!=favorite_get)return 0;
    favorite_link=(Link){&favorite_star,*head};
    *head=&favorite_link;
    return 1;
}

typedef struct {const char *name;int value;Byte locked,checked,pad[2];} FavoriteFilter;
typedef struct {FavoriteFilter *first,*end,*limit;} FavoriteFilters;
_Static_assert(sizeof(FavoriteFilter)==16,"FM6 CarFilters entry");
static void favorite_filters(FavoriteFilters *rows,FavoriteFilter *last){
    typedef void (*Append)(FavoriteFilters *,FavoriteFilter *);
    Append append=(Append)(image+0x35301c);
    append(rows,last);
    FavoriteFilter extra={favorite_name,1,1,0,{0}};
    append(rows,&extra);
}
static int favorite_predicate(Byte *row,const char *name){
    return name==favorite_name ? favorites_contains(favorite_key(row)) : favorite_field(row,name);
}
static FavoriteFilter *favorite_filter(Byte *page){
    FavoriteFilters *rows=*(FavoriteFilters **)(page+0x9b8);
    if(rows)for(FavoriteFilter *f=rows->first;f!=rows->end;++f)
        if(f->name==favorite_name)return f;
    return NULL;
}
static unsigned favorite_neighbor(Byte *page){
    Byte *list=*(Byte **)(page+0x998);
    Byte *store=list?*(Byte **)(list+0x50):NULL;
    Byte *array=store?*(Byte **)(store+0x28):NULL;
    Byte **cars=array?*(Byte ***)(array+0x28):NULL;
    int n=store?*(int *)(store+0x30):0;
    if(cars && n<=32768)for(int i=0;i<n;++i){
        FavoriteCar key=favorite_key(cars[i]);
        if(key.id && favorites_contains(key))return key.id;
    }
    return 0;
}
static void favorite_available(Byte **owner,FavoriteFilter *f){
    if(f->name!=favorite_name){
        ((void (*)(Byte **,FavoriteFilter *))(image+0xb7d0d4))(owner,f);
        return;
    }
    int available=favorite_neighbor(*owner)!=0;
    // F113 exposes filters as Name_Value. For a division with no eligible
    // favorites, bind only a disabled placeholder, never an active predicate.
    int placeholder=!available && career_mode(*owner)==0x30;
    f->value=placeholder?0:1;
    f->locked=!available && !placeholder;
    if(!available)f->checked=0;
}
enum { FAVORITE_ACTION=0x454f };
// Immediately before the garage builds its popup, RBX is the list and
// RSI is the selected CarRecord. Preserve the original title constructor.
static void **favorite_menu(void **out,void *list,Byte *row){
    FavoriteCar car=favorite_key(row);
    if(list && car.id && car.model){
        void *label=NULL,*item=NULL;
        int action=FAVORITE_ACTION;
        const LocalizedText *text = fm6_localized_text();
        const wchar_t *prompt = favorites_contains(car) ? text->favorite_remove : text->favorite_add;
        char utf8[256];
        if (WideCharToMultiByte(CP_UTF8, 0, prompt, -1, utf8, sizeof(utf8), NULL, NULL))
            ((void **(*)(void **,const char *))(image+0x5687f8))(&label, utf8);
        if(label){
            ((void **(*)(void **,int *,void **))(image+0xbfa8e8))(&item,&action,&label);
            ((void (*)(void **))(image+0xeee94))(&label);
            if(item){
                ((void (*)(void *,int,void *))(*(void ***)list)[8])(list,0,item);
                release_ui(item);
            }
        }
    }
    return ((void **(*)(void **))(image+0x187be4))(out);
}
static void favorite_action(Byte *page,int action,Byte *row){
    if(action!=FAVORITE_ACTION){
        ((void (*)(Byte *,int,Byte *))(image+0xbdfc9c))(page,action,row);
        return;
    }
    FavoriteCar car=favorite_key(row);
    if(!car.id || !car.model)return;
    int remove=favorites_contains(car);
    if(!favorites_set(car,!remove))return;
    FavoriteFilter *f=favorite_filter(page);
    if(f){
        f->locked=remove && !favorite_neighbor(page);
        if(remove && f->checked){
            if(f->locked)f->checked=0;
            ((void (*)(Byte *,Byte))(image+0xb803dc))(page,1);
            return;
        }
    }
    // Rebind the active group like native car selection (BA3377), preserving
    // the actual selected copy even in a special group such as Current Car.
    void *selector=*(void **)(page+0x988);
    if(selector && *(void **)(page+0x9a8) && *(void **)(page+0x9a0)){
        ++*(unsigned *)(row+0x10);
        ((void (*)(Byte *,int))(image+0x372328))(page,*(int *)(page+0x9b0));
        ((void (*)(void *,void *,void *))(image+0x120760))(selector,*(void **)(image+0x1d891d8),row);
        release_ui(row);
    }
}

// Use the native rating star's alpha without its red tint.
#define FAVORITE_MASK "><Rectangle.OpacityMask><ImageBrush ImageSource=\"/Textures/Data_Bound/UI_Symbols/Star_Full.png\" Stretch=\"Uniform\"/></Rectangle.OpacityMask></Rectangle>"
static int favorite_layout(char *src,size_t capacity,char *dst,size_t *size,int kind){
    static const char star[]=
        "<Rectangle x:Name=\"EoFavoriteStar\" Fill=\"White\" Width=\"24\" Height=\"24\" Margin=\"2,0\" Visibility=\"{Binding EoFavorite, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\"" FAVORITE_MASK;
    static const char legend[]=
        "<Rectangle x:Name=\"EoFavoriteLegend\" Fill=\"White\" Width=\"24\" Height=\"24\"" FAVORITE_MASK
        "<TextBlock Margin=\"10,0,40,0\" Text=\"@\" Style=\"{StaticResource HelpBaseTextBlockStyle}\" Effect=\"{DynamicResource DefaultDropShadowEffect}\"/>";
#undef FAVORITE_MASK
    static const char filter[]=
        "<ContentControl Style=\"{StaticResource AssistsOptionsControlStyle}\" Visibility=\"{Binding EoFavorite_0.IsEnabled, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\">"
        "<ToggleButton Tag=\"@\" Focusable=\"False\" IsEnabled=\"False\" Opacity=\"0.5\" Style=\"{StaticResource CheckBoxControlStyle}\"/></ContentControl>"
        "<ContentControl x:Name=\"EoFavoriteControl\" Style=\"{StaticResource AssistsOptionsControlStyle}\" Visibility=\"{Binding EoFavorite_1.IsEnabled, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\">"
        "<ToggleButton x:Name=\"Favorites\" Tag=\"@\" Focusable=\"True\" IsEnabled=\"{Binding EoFavorite_1.IsEnabled}\" IsChecked=\"{Binding EoFavorite_1.IsActive}\" Style=\"{StaticResource CheckBoxControlStyle}\"/></ContentControl>";
    size_t n=*size;
    // Native storyboards control the legend itself. Gate its parent on Buy Cars.
    if(kind==3){
        const char *start=text_find_unique(dst,n,"<StackPanel x:Name=\"StackPanel_IconRecommended\"");
        const char *end=start?text_find(start,dst+n-start,"</StackPanel>"):NULL;
        if(end){
            static const char wrap[]="<Grid Visibility=\"{Binding EoShowRecommendations, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Visible}\">";
            size_t a=start-dst,b=end-dst+sizeof("</StackPanel>")-1;
            size_t w=sizeof(wrap)-1,total=w+sizeof("</Grid>")-1;
            if(n+total>capacity)return 0;
            for(size_t i=n;i>b;--i)dst[i+total-1]=dst[i-1];
            for(size_t i=b;i>a;--i)dst[i+w-1]=dst[i-1];
            memory_copy(dst+a,wrap,w);
            memory_copy(dst+b+w,"</Grid>",sizeof("</Grid>")-1);
            n+=total;
        }
    }
    if (!favorites_enabled()) {
        if (kind != 3) return 0;
        if (make_key || make_pad) return make_layout(src, capacity, dst, n);
        if (n == *size) return 0;
        memory_copy(src, dst, n);
        for (size_t i = n; i < capacity; ++i) src[i] = ' ';
        return 1;
    }
    const char *insert = star;
    char translated[sizeof(filter) + sizeof(legend) + 512];
    if (kind != 1) {
        const LocalizedText *text = fm6_localized_text();
        const wchar_t *label = kind == 2 ? text->favorites : text->favorite_legend;
        char value[256];
        if (!WideCharToMultiByte(CP_UTF8, 0, label, -1, value, sizeof(value), NULL, NULL)) return 0;
        const char *layout = kind == 2 ? filter : legend;
        size_t used = 0;
        for (; *layout; ++layout) {
            const char *part = *layout == '@' ? value : layout;
            size_t length = part == value ? text_length(value) : 1;
            if (used + length >= sizeof(translated)) return 0;
            memory_copy(translated + used, part, length);
            used += length;
        }
        translated[used] = 0;
        insert = translated;
    }
    const char *at=text_find_unique(dst,n,kind==1?"<Image x:Name=\"Image_MetaRecommended\"":
        kind==2?"<ContentControl x:Name=\"Control_NotOwned\"":"<StackPanel x:Name=\"StackPanel_IconCurrent\"");
    if(at && kind==3)at=text_find(at,dst+n-at,"</StackPanel>");
    size_t add=text_length(insert);
    if(!at || n+add>capacity)return 0;
    size_t pos=at-dst;
    for(size_t i=n;i>pos;--i)dst[i+add-1]=dst[i-1];
    memory_copy(dst+pos,insert,add);
    *size=n+add;
    if(kind==3 && (make_key || make_pad))return make_layout(src,capacity,dst,*size);
    memory_copy(src,dst,*size);
    for(size_t i=*size;i<capacity;++i)src[i]=' ';
    return 1;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void fm6_test_filter(Byte *page,FavoriteFilter *f){
    f->name=favorite_name;
    favorite_available(&page,f);
}
__declspec(dllexport) int fm6_test_favorite(Byte *page,Byte *row,unsigned slot,int toggle){
    favorite_slot=slot;
    if(toggle)favorite_action(page,FAVORITE_ACTION,row);
    return favorite_predicate(row,favorite_name);
}
__declspec(dllexport) void fm6_reload_favorites(const wchar_t *dir){
    favorites_open_ini(dir,L"FM6_ExtraOptions.ini");
}
#endif
