#include "shared/addons.h"
#include "fm6/drivers.h"
#include "shared/addon_wheels.h"
#include "shared/carbin_patch.h"
#include "shared/plugins.h"
#include "shared/addon_xml.h"
#include "shared/support.h"
#include "shared/logging.h"
#define EO_ZIP_PRIMITIVES_ONLY
#include "shared/addon_xml_zip.h"

typedef unsigned char U8;
typedef struct { U8 *p; unsigned n,cap; } Buffer;
static void release(void *p){if(p)HeapFree(GetProcessHeap(),0,p);}
static void *alloc(size_t n){return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,n);}
static int append(Buffer *b,const void *p,unsigned n){
    if(n>0x3fffffff-b->n)return 0;
    if(b->cap<b->n+n){
        unsigned cap=b->n+n+4096+b->n/4;
        U8 *ptr=b->p?HeapReAlloc(GetProcessHeap(),0,b->p,cap):alloc(cap);
        if(!ptr)return 0;
        b->p=ptr;b->cap=cap;
    }
    if(n)memory_copy(b->p+b->n,p,n);
    b->n+=n;return 1;
}
static void put16(U8 *p,unsigned v){p[0]=v;p[1]=v>>8;}
static void put32(U8 *p,unsigned v){put16(p,v);put16(p+2,v>>16);}
static int number(Buffer *b,unsigned v){
    U8 digit='0'+v%10;
    return (v<10 || number(b,v/10)) && append(b,&digit,1);
}
static int read_blob(const wchar_t *path,Buffer *b){
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE)return 0;
    LARGE_INTEGER n;
    int ok=GetFileSizeEx(h,&n) && n.QuadPart>=0 && n.QuadPart<0x40000000 &&
        (b->p=alloc(n.LowPart+1)) && zip_read(h,0,b->p,n.LowPart);
    if(ok)b->n=b->cap=n.LowPart;
    CloseHandle(h);return ok;
}
static int save_blob(const wchar_t *path,Buffer *b){
    HANDLE h=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h==INVALID_HANDLE_VALUE)return 0;
    DWORD n=0;int ok=WriteFile(h,b->p,b->n,&n,NULL) && n==b->n;
    CloseHandle(h);return ok;
}

static wchar_t cache[PATH_CAPACITY],media[PATH_CAPACITY],path[PATH_CAPACITY],dest[PATH_CAPACITY];
typedef struct File {struct File *next,*bucket;unsigned index;HANDLE temporary;volatile LONG reported;wchar_t *name,*disk;} File;
static File *files,*loose;
static File badge_file;
static LONG badge_ready;
void fm6_badge_publish(wchar_t *path,HANDLE owner){
    badge_file.name=L"ui\\textures\\data_bound\\badgesfm6\\default\\__eo_gamerpic__.png";
    badge_file.disk=path;
    badge_file.temporary=owner;
    InterlockedExchange(&badge_ready,1);
}
static File *badge_asset(const wchar_t *name){
    if(!InterlockedCompareExchange(&badge_ready,0,0))return NULL;
    if(!lstrcmpiW(name,badge_file.name) ||
       !lstrcmpiW(name,L"ui\\textures\\data_bound\\badgesfm6\\default\\__eo_gamerpic__.swatchbin"))
        return &badge_file;
    return NULL;
}
// Preserve newest-first traversal within each chain. Use ordinal case folding
// for lookup; non-ASCII names use a dedicated bucket for Windows casing.
static File *index_table[2][1024];
static unsigned file_slot(const wchar_t *name){
    unsigned hash=0;
    for(;*name;name++){
        unsigned ch=*name;
        if(ch>=128)return 1023;
        hash=hash*33+(ch>='A' && ch<='Z'?ch+32:ch);
    }
    return hash%1023;
}
static int add_file(File **list,const wchar_t *name,const wchar_t *disk){
    unsigned n=lstrlenW(name)+1,m=lstrlenW(disk)+1;
    File *f=alloc(sizeof(File)+(m+n)*sizeof(wchar_t));
    if(!f)return 0;
    f->name=(wchar_t *)(f+1);f->disk=f->name+n;
    lstrcpyW(f->name,name);lstrcpyW(f->disk,disk);
    File **slot=&index_table[list==&loose][file_slot(name)];
    f->bucket=*slot;*slot=f;
    f->next=*list;*list=f;return 1;
}
static File *find(File *list,const wchar_t *name){
    if(!list)return NULL;
    for(File *f=index_table[list==loose][file_slot(name)];f;f=f->bucket)
        if(CompareStringOrdinal(f->name,-1,name,-1,TRUE)==CSTR_EQUAL)return f;
    return NULL;
}

// Resolve the winning carbin lazily, including generated patch layers.
extern int fm6_authored_wheel(const char *,size_t);
static U8 *wheel_carbin(const char *donor,unsigned *size){
    wchar_t name[96],member[104],rel[220],archive[108];
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,donor,-1,name,96))return NULL;
    unsigned n=lstrlenW(name);
    lstrcpyW(member,name);lstrcpyW(member+n,L".carbin");
    lstrcpyW(archive,L"cars\\");lstrcpyW(archive+5,name);
    lstrcpyW(rel,archive);lstrcpyW(rel+5+n,L"\\");lstrcpyW(rel+6+n,member);
    lstrcpyW(archive+5+n,L".zip");
    File *base=find(loose,rel),*zip=find(loose,archive);
    if(base && (!zip || base->index>=zip->index)){
        Buffer data={0};
        if(!read_blob(base->disk,&data)){release(data.p);return NULL;}
        *size=data.n;
        return data.p;
    }
    return zip?addon_zip_read(zip->disk,member,size):NULL;
}

#include "fm6/driver_catalog.inl"

// Use Windows SQLite on a private copy. No game connection crosses the ABI.
static int database(void){
    int needed=plugins_configured();
    for(unsigned i=0;i<addons_count();i++)if(addons_database_document(i))needed=1;
    if(needed && !addons_cache_folder(cache,L"fm6-db"))return 0;
    HMODULE lib=LoadLibraryExW(L"winsqlite3.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!lib)return 0;
    AddonSqlite api;
#define SQL(fn) if(!(api.fn=(void *)GetProcAddress(lib,"sqlite3_" #fn)))return 0
    SQL(open);SQL(close);SQL(prepare);SQL(step);SQL(finalize);SQL(column_count);
    SQL(column_int64);SQL(column_text);SQL(backup_init);SQL(backup_step);SQL(backup_finish);
#undef SQL
    addons_database_profile(NULL,&api);
    addon_database_parameters(NULL,0,lib);
    static char utf8[PATH_CAPACITY*4];
    int (*open_v2)(const char *,void **,int,const char *)=(void *)GetProcAddress(lib,"sqlite3_open_v2");
    if(!open_v2 || !path_join(path,media,L"db\\GameDB.slt") || (needed && !path_join(dest,cache,L"GameDB.slt")) ||
       !WideCharToMultiByte(CP_UTF8,0,path,-1,utf8,sizeof(utf8),NULL,NULL))return 0;
    void *db=NULL,*out=NULL;
    if(open_v2(utf8,&db,1,NULL)){if(db)api.close(db);return 0;}
    if(!needed){driver_rows(&api,db);api.close(db);return 1;}
    void *original=db;
    addons_merge_database(&db);
    if(db==original){
        if(!plugins_configured()){driver_rows(&api,db);api.close(db);return 1;}
        db=addon_database_clone(original);api.close(original);
        if(!db)return 0;
    }
    if(plugins_configured()){
        // Run callbacks on a private connection after the reusable cache snapshot.
        plugins_database_ready(db);
        plugins_database_ready(NULL);
        if(!addon_database_check(db)){api.close(db);return 0;}
    }
    driver_rows(&api,db);
    addon_wheels_bind_fm6(wheel_carbin,fm6_authored_wheel);
    addon_wheels_register_database(db);
    int ok=0;
    if(WideCharToMultiByte(CP_UTF8,0,dest,-1,utf8,sizeof(utf8),NULL,NULL) && !api.open(utf8,&out)){
        void *copy=api.backup_init(out,"main",db,"main");
        if(copy){
            int result=api.backup_step(copy,-1);
            ok=!api.backup_finish(copy) && result==101;
        }
    }
    if(out)api.close(out);
    api.close(db);
    return ok && add_file(&files,L"db\\GameDB.slt",dest);
}

// FM6 .str v3 stores two offset-indexed blocks (values and symbolic names).
static const JsonValue *named(const JsonValue *obj,const char *name){
    for(const JsonValue *v=obj?obj->child:NULL;v;v=v->next)
        if(v->name && text_equal_ignore_case(v->name,name))return v;
    return NULL;
}
static int extend_block(Buffer *out,const U8 *block,unsigned len,const JsonValue *table,int keys){
    if(len<12 || zip32(block)!=len-12)return 0;
    unsigned n=zip32(block+8),bytes=zip32(block+4);
    if(n>(len-12)/8 || bytes!=len-12-8*n)return 0;
    unsigned start=out->n;
    if(!append(out,block,12+n*8))return 0;
    Buffer pool={0};
    int ok=append(&pool,block+12+n*8,bytes);
    for(const JsonValue *v=table->child;ok && v;v=v->next){
        unsigned id=0;
        for(const char *p=v->name;*p;p++)id=id*10+*p-'0';
        unsigned j=0;
        while(j<n && zip32(out->p+start+12+8*j)!=id)j++;
        if(keys && j<n)continue;
        U8 entry[8];
        put32(entry,id);put32(entry+4,pool.n);
        if(j==n){ok=append(out,entry,8);n++;}
        else memory_copy(out->p+start+12+8*j,entry,8);
        const char *text=keys?v->name:v->text;
        int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,NULL,0);
        wchar_t *wide=units?alloc(units*2):NULL;
        ok=ok && wide && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,wide,units) &&
           append(&pool,wide,units*2);
        release(wide);
    }
    put32(out->p+start,pool.n+8*n);put32(out->p+start+4,pool.n);put32(out->p+start+8,n);
    ok=ok && append(out,pool.p,pool.n);
    release(pool.p);return ok;
}
static int strings(Buffer *blob,const JsonValue *table){
    const U8 *p=blob->p;
    if(blob->n<24 || zip32(p)!=0x20300 || zip32(p+4)!=12)return 0;
    unsigned off=zip32(p+8);
    Buffer result={0};
    if(off<12 || off>blob->n || !append(&result,p,12) ||
       !extend_block(&result,p+12,off-12,table,0)){release(result.p);return 0;}
    put32(result.p+8,result.n);
    if(!extend_block(&result,p+off,blob->n-off,table,1)){release(result.p);return 0;}
    release(blob->p);*blob=result;return 1;
}


static int scan(unsigned index,const wchar_t *folder,const wchar_t *prefix,unsigned depth){
    if(depth>32)return 0;
    WIN32_FIND_DATAW entry;
    if(!path_join(path,folder,L"*"))return 0;
    HANDLE h=FindFirstFileW(path,&entry);
    if(h==INVALID_HANDLE_VALUE){
        DWORD error=GetLastError();
        return error==ERROR_FILE_NOT_FOUND || (!depth && error==ERROR_PATH_NOT_FOUND);
    }
    wchar_t *full=alloc(PATH_CAPACITY*4),*relative=full?full+PATH_CAPACITY:NULL;
    int ok=full!=NULL;
    do{
        if(!ok)break;
        if(!lstrcmpiW(entry.cFileName,L".") || !lstrcmpiW(entry.cFileName,L"..") ||
           (entry.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;
        ok=path_join(full,folder,entry.cFileName);
        if(*prefix)ok=ok && path_join(relative,prefix,entry.cFileName);
        else lstrcpyW(relative,entry.cFileName);
        if(ok)ok=(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?
            scan(index,full,relative,depth+1):add_file(&loose,relative,full);
        if(ok && !(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))loose->index=index;
    }while(ok && FindNextFileW(h,&entry));
    if(ok && GetLastError()!=ERROR_NO_MORE_FILES)ok=0;
    release(full);FindClose(h);return ok;
}
static U8 *game;
void fm6_mods_bind(U8 *base){game=base;}
static int has_strings;
static int localize(Buffer *data,const U8 *src,unsigned size,const char *path){
    const char *name=path,*previous=path;
    for(const char *p=path;*p;p++)if(*p=='/' || *p=='\\'){previous=name;name=p+1;}
    if(name-previous<3 || name-previous>4)return 1;
    char language[4]={0};
    memory_copy(language,previous,name-previous-1);
    unsigned n=text_length(name);
    if(n<5 || n>=134 || !text_equal_ignore_case(name+n-4,".str"))return 1;
    if(text_equal_ignore_case(name,"MyProfile.str"))driver_language(language);
    char key[134]={0};memory_copy(key,name,n-4);
    for(unsigned i=0;i<addons_count();i++){
        const JsonValue *doc=addons_strings_document(i);
        if(!doc || !addons_media_active(i))continue;
        const JsonValue *langs=named(doc,"languages"),*fallback=named(doc,"fallback_language");
        const JsonValue *a=named(named(langs,fallback?fallback->text:"EN"),key),*b=named(named(langs,language),key);
        if((a || b) && !data->p && !append(data,src,size))return 0;
        if(a && !strings(data,a))return 0;
        if(b && b!=a && !strings(data,b))return 0;
    }
    return 1;
}
// The native constructor has finished reading the stream, but the parser
// has not seen it yet. Match its aligned allocation and destructor pair.
typedef struct {U8 reserved[0x30];U8 *data;unsigned size;} TableStream;
typedef struct {char storage[16];size_t length,capacity;} TablePath;
static TableStream *read_table(void *self,void *file,const TablePath *path){
    TableStream *t=((TableStream *(*)(void *,void *))(game+0x24237c))(self,file);
    if(!t || !t->data || !t->size || t->size>XML_LIMIT || !path || path->length>path->capacity)return t;
    const char *name=path->capacity<16?path->storage:*(const char *const *)path->storage;
    Buffer data={0};
    if(name && localize(&data,t->data,t->size,name) && data.p){
        U8 *next=((U8 *(*)(size_t,size_t))(game+0x21b5b0))(data.n,4);
        if(next){
            memory_copy(next,data.p,data.n);
            U8 *old=t->data;
            t->data=next;t->size=data.n;
            ((void (*)(void *))(game+0x21b588))(old);
            log_append("FM6 MODS: merged string table in memory.\r\n");
        }
    }
    release(data.p);
    return t;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) unsigned fm6_test_strings(const char *path,U8 *src,unsigned size,U8 *out,unsigned cap){
    Buffer data={0};
    unsigned n=localize(&data,src,size,path) && data.n<=cap?data.n:0;
    if(n)memory_copy(out,data.p,n);
    release(data.p);return n;
}
#endif
static int inspect_zip(Buffer *line,Buffer *src,const wchar_t *relative){
    if(src->n<22)return 0;
    unsigned end=src->n-22;
    while(end && zip32(src->p+end)!=0x06054b50 && src->n-end<=65557)end--;
    U8 *tail=src->p+end;
    unsigned at=zip32(tail+16),count=zip16(tail+10);
    if(zip32(tail)!=0x06054b50 || at>end || zip32(tail+12)!=end-at)return 0;
    
    if((!number(line,at) || !append(line,"\" dirsize=\"",11) ||
        !number(line,src->n-at) || !append(line,"\" direntries=\"",14) ||
        !number(line,count) || !append(line,"\" />",4) || !add_file(&files,relative,find(loose,relative)->disk)))return 0;
    return 1;
}
static int prefix(const wchar_t *s,const wchar_t *p,unsigned n){
    return (unsigned)lstrlenW(s)>=n && CompareStringOrdinal(s,n,p,n,TRUE)==CSTR_EQUAL;
}
static int process_line(Buffer *out,const char *s,unsigned len,unsigned index){
    static const char head[]="path=\"game:\\media\\";
    const char *p=text_find(s,len,head),*attr=text_find(s,len," dirstart=");
    if(!p || !attr)return append(out,s,len);
    p+=sizeof(head)-1;
    const char *end=text_find(p,len-(p-s),"\"");
    if(!end || end-p<=4 || end-p>=1024)return append(out,s,len);
    static wchar_t rel[1024];
    int n=MultiByteToWideChar(CP_UTF8,0,p,end-p,rel,1023);
    if(n<=4)return 0;
    rel[n]=0;
    if(lstrcmpiW(rel+n-4,L".zip"))return append(out,s,len);
    File *whole=find(loose,rel);
    if(!whole)return append(out,s,len);
    Buffer src={0};
    int ok=read_blob(whole->disk,&src) &&
        append(out,s,(unsigned)(attr-s)+sizeof(" dirstart=\"")-1) &&
        inspect_zip(out,&src,rel);
    release(src.p);
    if(!ok)log_append_value("FM6 MODS: failed at ZipManifest line ",index);
    return ok;
}
static int apply_carbin(File *patch,Buffer *data){
    Buffer json={0};
    if(!read_blob(patch->disk,&json)){release(json.p);return 0;}
    JsonDocument doc={0};void *temp=NULL;
    size_t bytes=0;U8 *out=NULL;const char *error=NULL;
    int ok=addon_json_parse(&doc,(char *)json.p,json.n) &&
           addon_ids_carbin_json(patch->index,doc.root,&temp) &&
           carbin_patch_apply(data->p,data->n,doc.root,&out,&bytes,&error);
    addon_ids_free_temporary(temp);
    addon_json_free(&doc);
    if(ok){
        release(data->p);
        *data=(Buffer){out,(unsigned)bytes,(unsigned)bytes};
    }else if(error){log_append("FM6 CARBIN: ");log_append(error);log_append("\r\n");}
    return ok;
}

// Resolve against the highest priority full replacement, then layer the
// remaining sidecars from low to high. Never repack the car archive.
static int prepare_carbins(void){
    static wchar_t rel[PATH_CAPACITY],archive[PATH_CAPACITY],side[PATH_CAPACITY];
    unsigned serial=0;
    File **layers=alloc(sizeof(File *)*addons_count());
    if(!layers)return 0;
    for(File *f=loose;f;f=f->next){
        unsigned n=lstrlenW(f->name);
        int patch=n>12 && !lstrcmpiW(f->name+n-12,L".carbin.json");
        int full=n>7 && !lstrcmpiW(f->name+n-7,L".carbin");
        int zip=n>4 && !lstrcmpiW(f->name+n-4,L".zip");
        if(!patch && !((full || zip) && addon_ids_changed(f->index)))continue;
        if(find(loose,f->name)!=f || n+16>=PATH_CAPACITY)continue;
        lstrcpyW(rel,f->name);
        if(patch)rel[n-5]=0;
        if(zip){
            if(n<10 || n*2+8>=PATH_CAPACITY || CompareStringOrdinal(rel,5,L"cars\\",5,TRUE)!=CSTR_EQUAL)continue;
            rel[n-4]=0;
            lstrcpyW(rel+lstrlenW(rel),L"\\");lstrcpyW(rel+lstrlenW(rel),f->name+5);
            lstrcpyW(rel+lstrlenW(rel)-4,L".carbin");
        }
        unsigned split=lstrlenW(rel);
        while(split && rel[split-1]!='\\')split--;
        if(!split)continue;
        lstrcpyW(side,rel);lstrcpyW(side+lstrlenW(side),L".json");
        if(!patch && find(loose,side))continue;
        lstrcpyW(archive,rel);lstrcpyW(archive+split-1,L".zip");
        File *whole=find(loose,archive),*base=find(loose,rel);
        if(base && whole && whole->index>base->index)base=NULL;
        File *source=base?base:whole;
        if(!patch && source!=f)continue;
        unsigned count=0;
        for(File *v=find(loose,side);v;v=v->bucket)
            if((!source || v->index>=source->index) && CompareStringOrdinal(v->name,-1,side,-1,TRUE)==CSTR_EQUAL && count<addons_count())
                layers[count++]=v;
        if(!count && (!source || !addon_ids_changed(source->index)))continue;
        Buffer data={0};
        if(base || (!whole && path_join(path,media,rel) && GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES)){
            if(!read_blob(base?base->disk:path,&data)){release(data.p);continue;}
        }else if(whole || path_join(path,media,archive)){
            data.p=addon_zip_read(whole?whole->disk:path,rel+split,&data.n);
        }
        if(!data.p){log_append("FM6 CARBIN: missing or unreadable base.\r\n");continue;}
        unsigned owner=source?source->index:0;
        int changed=source && addon_ids_changed(owner) &&
            carbin_remap_ids(data.p,data.n,addon_ids_carbin_value,(void *)(uintptr_t)owner);
        while(count){
            File *layer=layers[--count];
            if(apply_carbin(layer,&data)){changed=1;owner=layer->index;}
        }
        if(changed && data.n>=23){
            unsigned id=zip32(data.p+19);
            if(source)id=addon_ids_lookup(source->index,"Data_Car","Id",id);
            put32(data.p+19,addon_ids_lookup(owner,"Data_Car","Id",id));
            if((!serial && !addons_cache_folder(cache,L"fm6-carbins")) || lstrlenW(cache)>MAX_PATH-15 ||
               !GetTempFileNameW(cache,L"car",0,dest)){
                release(data.p);release(layers);return 0;
            }
            HANDLE tmp=CreateFileW(dest,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                NULL,TRUNCATE_EXISTING,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);
            DWORD written=0;
            if(tmp==INVALID_HANDLE_VALUE || !WriteFile(tmp,data.p,data.n,&written,NULL) ||
               written!=data.n || !add_file(&loose,rel,dest)){
                if(tmp!=INVALID_HANDLE_VALUE)CloseHandle(tmp);
                else DeleteFileW(dest);
                release(data.p);release(layers);return 0;
            }
            loose->temporary=tmp;
            loose->index=owner;serial++;
        }
        release(data.p);
    }
    release(layers);
    if(serial)log_append_value("FM6 CARBIN: merged assets=",serial);
    return 1;
}

// Cars use the archive stem. A track's ribbons and other volumes share
// the first directory below tracks. Only newly mounted ZIPs reach here.
static int register_volume(Buffer *list,const wchar_t *path,unsigned length){
    // Local files need no extra install payload. Keep the original car
    // association and use the base Rio installation for environments.
    static const wchar_t car[]=L"<Content xmlns:eo=\"urn:extra-options\" eo:op=\"append\" Type=\"Car\"><Chunk eo:op=\"append\" Id=\"3239\"/></Content>";
    static const wchar_t track[]=L"<Content xmlns:eo=\"urn:extra-options\" eo:op=\"append\" Type=\"Environment\"><Chunk eo:op=\"append\" Id=\"80\"/>"
        L"<Chunk eo:op=\"append\" Id=\"3149\"/><Chunk eo:op=\"append\" Id=\"3159\"/></Content>";
    AddonContent item={0};
    if(length>9 && prefix(path,L"cars\\",5)){
        item=(AddonContent){L"Car",car,path+5,length-9,0};
    }else if(length>11 && prefix(path,L"tracks\\",7)){
        unsigned end=7;
        while(end<length-4 && path[end]!='\\')end++;
        if(end==7 || end==length-4)return 1;
        item=(AddonContent){L"Environment",track,path+7,end-7,0};
    }else return 1;
    for(unsigned i=0;i<item.length;i++){
        wchar_t c=item.name[i];
        if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') ||
             c=='_' || c=='-' || c==' '))return 1;
    }
    AddonContent *items=(AddonContent *)list->p;
    for(unsigned i=0;i<list->n/sizeof(item);i++)
        if(!lstrcmpW(items[i].type,item.type) &&
           CompareStringOrdinal(items[i].name,items[i].length,item.name,item.length,TRUE)==CSTR_EQUAL)return 1;
    return append(list,&item,sizeof(item));
}

static int prepare_catalog(Buffer *list){
    if(!list->n)return 1;
    File *base=find(loose,L"ContentManifest.xml");
    if(!base && !path_join(path,addons_content_directory(),L"ContentManifest.xml"))return 0;
    wchar_t *merged=NULL;
    int ok=addon_xml_catalog(base?base->disk:path,(AddonContent *)list->p,list->n/sizeof(AddonContent),&merged);
    if(merged)ok=add_file(&files,L"ContentManifest.xml",merged);
    release(merged);
    return ok;
}

static int prepare_media(void){
    has_strings=0;
    for(unsigned i=0;i<addons_count();i++){
        if(!addons_media_active(i))continue;
        const wchar_t *folder=addons_media_folder(i);
        if(!plugins_scan_media(i,scan) || (folder && !scan(i,folder,L"",0)))return 0;
        if(addons_strings_document(i))has_strings=1;
    }
    if(!loose)return 1;
    if(!prepare_carbins())return 0;
    // Resolve XML sidecars in the same priority order as normal files.
    for(File *f=loose;f;f=f->next){
        unsigned n=lstrlenW(f->name);
        if(n<=10 || lstrcmpiW(f->name+n-10,L".xml.patch"))continue;
        lstrcpyW(path,f->name);path[n-6]=0;
        File *base=find(loose,path);
        if(base && base->index>f->index)continue;
        wchar_t *merged=addon_xml_path(f->index,path);
        if(merged){
            int ok=add_file(&loose,path,merged);
            release(merged);
            if(!ok)return 0;
            loose->index=f->index;
        }
    }
    int has_zip=0;
    for(File *f=loose;f;f=f->next){
        unsigned n=lstrlenW(f->name);
        if(n>=4 && !lstrcmpiW(f->name+n-4,L".zip"))has_zip=1;
    }
    if(!has_zip)return 1;
    Buffer src={0},out={0};
    int ok=path_join(path,media,L"ZipManifest.xml") && read_blob(path,&src);
    unsigned index=0;
    for(unsigned offset=0;ok && offset<src.n;){
        unsigned end=offset;
        while(end<src.n && src.p[end]!='\r' && src.p[end]!='\n')end++;
        ok=process_line(&out,(char *)src.p+offset,end-offset,++index);
        offset=end;
        while(end<src.n && (src.p[end]=='\r' || src.p[end]=='\n'))end++;
        ok=ok && append(&out,src.p+offset,end-offset);
        offset=end;
    }
    Buffer catalog={0};
    // Register complete new ZIP volumes that the stock manifest doesn't list.
    const char *close=ok?text_find((char *)out.p,out.n,"</ZipFiles>"):NULL;
    if(!close)ok=0;
    if(ok)out.n=(unsigned)(close-(char *)out.p);
    for(File *f=loose;ok && f;f=f->next){
        unsigned len=lstrlenW(f->name);
        if(len<5 || lstrcmpiW(f->name+len-4,L".zip") || find(files,f->name) || find(loose,f->name)!=f)continue;
        char name[2048];
        int n=WideCharToMultiByte(CP_UTF8,0,f->name,-1,name,sizeof(name),NULL,NULL);
        if(!n || text_find(name,n,"&")){ok=0;break;}
        static const char start[]="  <Zip version=\"1\" path=\"game:\\media\\",stop[]="\" priority=\"80\"";
        Buffer zip={0};
        ok=register_volume(&catalog,f->name,len) && read_blob(f->disk,&zip) &&
            append(&out,start,sizeof(start)-1) && append(&out,name,n-1) && append(&out,stop,sizeof(stop)-1) &&
            append(&out," dirstart=\"",11) && inspect_zip(&out,&zip,f->name) && append(&out,"\r\n",2);
        release(zip.p);
    }
    ok=ok && append(&out,"</ZipFiles>",11);
    ok=ok && addons_cache_folder(cache,L"fm6-xml") && path_join(dest,cache,L"ZipManifest.xml") && save_blob(dest,&out) &&
        add_file(&files,L"ZipManifest.xml",dest) && prepare_catalog(&catalog);
    release(catalog.p);
    release(src.p);release(out.p);
    return ok;
}

// Shared_UI routes Accept, Back and eleven Forzavista cues directly to
// UI_UnDucked. Leave that parent (including Music_RaceEnd) at native gain.
// Only change the output GUID on known input buses in a temporary copy.
static int route_ui_bank(U8 *data,unsigned size){
    static const struct {unsigned offset,category; U8 input[16];} routes[]={
        {11276,1,"\xb8\xe6\xbf\x17\xbe\x20\x0e\x42\x92\xc9\x84\xc2\xc6\xbb\x40\x68"}, // UI_FV_Headlights
        {116,0,"\x01\x69\xf2\xeb\x5b\xf3\x4a\x49\x9a\x67\x04\xee\x67\x29\xf1\x66"}, // UI_Nav_Back
        {12392,1,"\xd6\x0f\xad\x88\xc8\xf7\x51\x43\x9c\xbd\x69\x62\x09\x4b\x43\x52"}, // UI_FV_Explode
        {12578,1,"\xd9\xdf\x35\x39\xfd\xcf\x13\x4f\xb7\xb1\x79\x9d\x1c\x69\x9b\x8a"}, // UI_FV_Dimensions_B
        {13880,1,"\xe8\x10\xad\xcb\xfe\xcd\x05\x47\xad\x4a\x93\x0c\x98\x6e\x1d\x50"}, // UI_FV_Tour_Info
        {1418,1,"\x20\x7a\xd2\x37\x5e\x1b\x19\x42\x8b\xc3\x98\xe3\xfc\xec\x77\x25"}, // UI_FV_Engine
        {14252,1,"\xea\x19\x62\xb2\xeb\x5f\xd0\x4b\x92\xab\xd8\x49\x9f\xe8\x52\x78"}, // UI_FV_Tires_B
        {14438,1,"\xec\xe5\xd7\xce\x4d\x4f\xe2\x4a\x81\xb2\xb1\x64\x7e\xfd\x18\x52"}, // UI_FV_Drivetrain
        {14624,1,"\xf2\xfe\xe9\xb6\xbc\xff\x23\x41\x95\xef\xc7\x5c\xea\x68\x38\x49"}, // UI_FV_Highlights
        {3278,1,"\x34\xff\x46\x0e\x0e\x0e\x2b\x4e\xb2\x0d\x0e\xf2\x85\xb8\x82\xb3"}, // UI_FV_Dimensions_A
        {6626,0,"\x79\xf6\x33\xb7\xcf\x2a\x99\x45\xb0\xf1\x3f\x97\x34\x52\x1a\xde"}, // UI_Nav_Accept
        {7370,1,"\x86\x6c\x7d\xf8\x4b\x87\x0d\x4d\x92\xce\xd9\x1b\x1d\x0f\xe9\xb3"}, // UI_FV_Tires_A
        {8486,1,"\x8d\x06\xf3\xb1\xac\xca\x02\x40\x86\xdf\x52\x03\x25\xd6\x2f\x4e"}, // UI_FV_Implode
    };
    static const U8 outputs[][16]={
        "\x4e\x18\x2b\xe2\x22\x59\xbd\x48\x93\x90\xac\x0b\x77\x40\x25\x66", // UI_Narrow, like the other navigation sounds
        "\x2a\xff\x0d\xc2\x52\x88\x76\x4c\x8a\x3a\x17\xce\xd1\x7c\xf1\x20"  // SFX/Forzavista
    };
    if(size<12 || !memory_equal(data,"RIFF",4) || !memory_equal(data+8,"FEV ",4))return 0;
    unsigned changed=0;
    for(unsigned i=0;i<ARRAY_COUNT(routes);i++){
        unsigned offset=routes[i].offset;
        if(offset<8 || offset>size-34)continue;
        U8 *input=data+offset;
        if(!memory_equal(input-8,"IBSB\x2a\0\0\0",8) || !memory_equal(input,routes[i].input,16) ||
           !memory_equal(input+16,"\x18\0" "\xcb\xab\x0a\x53\x60\x85\x17\x44\xbf\xfd\x63\xab\xeb\x44\x35\xda",18))continue;
        memory_copy(input+18,outputs[routes[i].category],16);
        changed++;
    }
    return changed;
}

static void prepare_ui_bank(void){
    static const wchar_t name[]=L"audio\\fmod\\durango\\Shared_UI.bank";
    File *source=find(loose,name);
    if(!source && !path_join(path,media,name))return;
    Buffer bank={0};
    if(read_blob(source?source->disk:path,&bank)){
        int count=route_ui_bank(bank.p,bank.n);
        wchar_t folder[MAX_PATH];
        DWORD n=GetTempPathW(MAX_PATH,folder);
        if(count && n && n<MAX_PATH-14 && GetTempFileNameW(folder,L"eoa",0,dest)){
            HANDLE tmp=CreateFileW(dest,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                NULL,TRUNCATE_EXISTING,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);
            DWORD written=0;
            if(tmp==INVALID_HANDLE_VALUE)DeleteFileW(dest);
            else if(!WriteFile(tmp,bank.p,bank.n,&written,NULL) || written!=bank.n || !add_file(&loose,name,dest))
                CloseHandle(tmp);
            else{
                loose->temporary=tmp;
                log_append_value("FM6 AUDIO: routed UI inputs=",count);
            }
        }
    }
    release(bank.p);
}

// File callbacks are installed even without a mod volume. Never expose
// a partial database or media index after a failed preparation.
static void clear_media_index(void){
    has_strings=0;
    for(unsigned i=0;i<1024;i++)index_table[0][i]=index_table[1][i]=NULL;
    while(files){File *next=files->next;release(files);files=next;}
    while(loose){File *next=loose->next;if(loose->temporary)CloseHandle(loose->temporary);release(loose);loose=next;}
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fm6_mods_prepare(const wchar_t *exe,const wchar_t *directory){
    InterlockedExchange(&profile_language,'E' | ('N'<<8));
    fm6_driver_count=0;
    static const Fm6Driver empty_driver;
    for(unsigned i=0;i<256;i++)memory_copy(fm6_drivers+i,&empty_driver,sizeof(empty_driver));
    clear_media_index();
    if(!addons_configure_fm6(exe,directory) || !path_join(media,addons_content_directory(),L"media"))return 0;
    if(!addons_count()){
        prepare_ui_bank();
        return 0; // Direct file redirection needs no extra mounted volume.
    }
    if(game){
        for(unsigned i=0;i<addons_count();i++){
            const wchar_t *root=addons_directory(i);
            if(!root || !path_join(path,root,L"plugins\\*.dll"))continue;
            WIN32_FIND_DATAW entry;
            HANDLE h=FindFirstFileW(path,&entry);
            if(h==INVALID_HANDLE_VALUE)continue;
            FindClose(h);plugins_configure(game,exe,1);break;
        }
    }
    if(!database() || !prepare_media()){
        clear_media_index();
        log_append("FM6 MODS: preparation failed, using original files.\r\n");return 0;
    }
    prepare_ui_bank();
    publish_drivers();
    if(fm6_driver_count)has_strings=1;
    log_append_value("FM6 MODS: discovered packages=",addons_count());
    return files!=NULL || loose!=NULL || has_strings;
}

static File *resolve(const wchar_t *name){
    if(!name)return NULL;
    wchar_t normalized[1024];
    for(unsigned i=0;name[i];i++)if(name[i]=='/'){
        if(lstrlenW(name)>=1024)return NULL;
        lstrcpyW(normalized,name);
        for(;normalized[i];i++)if(normalized[i]=='/')normalized[i]='\\';
        name=normalized;break;
    }
    // The file system can also pass a device-qualified path to these imports.
    // Only recognize the exact media tree or game-relative names.
    static LONG seen;
    if(!InterlockedCompareExchange(&seen,1,0))
        log_append(EO_LOG_SECTION("MEDIA AND INTERFACE") "FM6 MODS: native file callbacks active.\r\n");
    // Accept game-relative and fully resolved Mount paths, including doubled separators.
    if(prefix(name,L"game:",5))name+=5;
    else if(prefix(name,L"g:\\",3))name+=3; // FM6's native game volume
    else{
        unsigned n=lstrlenW(media);
        if(prefix(name,L"\\\\?\\",4))name+=4;
        if(n>6 && prefix(name,media,n) && name[n]=='\\')name+=n-5;
        else if(n>6 && prefix(name,media,n-5) && !lstrcmpiW(name+n-5,L"ContentManifest.xml"))name+=n-5;
        else if(prefix(name,L".\\",2))name+=2;
    }
    while(*name=='\\')name++;
    if(!lstrcmpiW(name,L"ContentManifest.xml")){
        File *manifest=find(files,L"ContentManifest.xml");
        if(!manifest)manifest=find(loose,L"ContentManifest.xml");
        if(manifest && !InterlockedExchange(&manifest->reported,1))
            log_append("FM6 MODS: serving addon ContentManifest.xml.\r\n");
        return manifest;
    }
    static const wchar_t alias[]=L"__fm6_mods__\\";
    if(prefix(name,alias,ARRAY_COUNT(alias)-1)){
        name+=ARRAY_COUNT(alias)-1;
        while(*name=='\\')name++;
        if(badge_asset(name))return &badge_file;
        File *f=find(files,name);
        if(!f)f=find(loose,name);
        if(f){
            static LONG seen_loose;
            if(!InterlockedExchange(&seen_loose,1))log_append("FM6 MODS: native loose lookup matched.\r\n");
        }
        return f;
    }
    if(!prefix(name,L"media\\",6)){
#ifdef EO_RUNTIME_DIAGNOSTICS
        // Native override probes are expected to miss when no loose file exists.
        if(prefix(name,L"mediaoverride\\",14) || prefix(name,L"mediapc\\",8))return NULL;
        static LONG unmatched;
        unsigned len=lstrlenW(name);
        if(((len>=10 && !lstrcmpiW(name+len-10,L"GameDB.slt")) ||
            (len>=15 && !lstrcmpiW(name+len-15,L"ZipManifest.xml"))) &&
            InterlockedIncrement(&unmatched)<=4){
            char trace[512];
            if(WideCharToMultiByte(CP_UTF8,0,name,-1,trace,sizeof(trace),NULL,NULL)){
                log_append("FM6 MODS: unmatched resource: ");log_append(trace);log_append("\r\n");
            }
        }
#endif
        return NULL;
    }
    name+=6;
    while(*name=='\\')name++;
    if(badge_asset(name))return &badge_file;
    File *f=find(files,name);
    if(!f)f=find(loose,name);
    if(f){
        static LONG opened;
        LONG bit=!lstrcmpiW(name,L"db\\GameDB.slt")?1:!lstrcmpiW(name,L"ZipManifest.xml")?2:4;
        if(!(InterlockedOr(&opened,bit)&bit))
            log_append(bit==1?"FM6 MODS: serving merged database.\r\n":bit==2?
                "FM6 MODS: serving updated ZIP manifest.\r\n":"FM6 MODS: serving media overrides.\r\n");
    }
    return f;
}
static File *resolve_a(const char *name){
    wchar_t wide[1024];
    return name && MultiByteToWideChar(CP_UTF8,0,name,-1,wide,1024)?resolve(wide):NULL;
}
static HANDLE (WINAPI **open2)(LPCWSTR,DWORD,DWORD,DWORD,LPCREATEFILE2_EXTENDED_PARAMETERS);
static HANDLE (WINAPI **openw)(LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
static HANDLE (WINAPI **opena)(LPCSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
static BOOL (WINAPI **attrw)(LPCWSTR,GET_FILEEX_INFO_LEVELS,LPVOID);
static BOOL (WINAPI **attra)(LPCSTR,GET_FILEEX_INFO_LEVELS,LPVOID);
// Only the generated carbin handles require sharing write and delete access.
static DWORD asset_share(const File *file,DWORD share){
    return file->temporary?share|FILE_SHARE_WRITE|FILE_SHARE_DELETE:share;
}
static HANDLE open_override(File *p,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES sec,DWORD mode,DWORD flags,HANDLE source){
    HANDLE h=CreateFileW(p->disk,access,asset_share(p,share),sec,mode,flags,source);
    DWORD error=GetLastError();
    if((access & (GENERIC_READ|FILE_READ_DATA)) && !p->reported){
        unsigned n=lstrlenW(p->name);
        if(((n>=4 && !lstrcmpiW(p->name+n-4,L".zip")) || (n>=9 && !lstrcmpiW(p->name+n-9,L".modelbin")) || p->temporary) &&
           !InterlockedExchange(&p->reported,1)){
            char text[1024];
            if(WideCharToMultiByte(CP_UTF8,0,p->name,-1,text,sizeof(text),NULL,NULL)){
                log_append(h==INVALID_HANDLE_VALUE?"FM6 MODS: open failed ":"FM6 MODS: opened override ");
                log_append(text);
                if(h==INVALID_HANDLE_VALUE)log_append_value(" Windows error=",error);
                else log_append("\r\n");
            }
        }
    }
    SetLastError(error);
    return h;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) HANDLE fm6_test_bank(const wchar_t *name){
    File *p=resolve(name);
    return p?open_override(p,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL):INVALID_HANDLE_VALUE;
}
#endif
static HANDLE WINAPI redirect2(LPCWSTR name,DWORD access,DWORD share,DWORD mode,LPCREATEFILE2_EXTENDED_PARAMETERS opt){
    File *p=mode==OPEN_EXISTING?resolve(name):NULL;
    if(!p)return (*open2)(name,access,share,mode,opt);
    return open_override(p,access,share,opt?opt->lpSecurityAttributes:NULL,mode,
        opt?opt->dwFileAttributes|opt->dwFileFlags|opt->dwSecurityQosFlags:FILE_ATTRIBUTE_NORMAL,opt?opt->hTemplateFile:NULL);
}
static HANDLE WINAPI redirectw(LPCWSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES sec,DWORD mode,DWORD flags,HANDLE h){
    File *p=mode==OPEN_EXISTING?resolve(name):NULL;
    return p?open_override(p,access,share,sec,mode,flags,h):(*openw)(name,access,share,sec,mode,flags,h);
}
static HANDLE WINAPI redirecta(LPCSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES sec,DWORD mode,DWORD flags,HANDLE h){
    File *p=mode==OPEN_EXISTING?resolve_a(name):NULL;
    return p?open_override(p,access,share,sec,mode,flags,h):(*opena)(name,access,share,sec,mode,flags,h);
}
static BOOL WINAPI attributesw(LPCWSTR name,GET_FILEEX_INFO_LEVELS mode,LPVOID out){
    File *p=resolve(name);
    return p?GetFileAttributesExW(p->disk,mode,out):(*attrw)(name,mode,out);
}
static BOOL WINAPI attributesa(LPCSTR name,GET_FILEEX_INFO_LEVELS mode,LPVOID out){
    File *p=resolve_a(name);
    return p?GetFileAttributesExW(p->disk,mode,out):(*attra)(name,mode,out);
}
// Mount one indexed folder above stock ZIPs using FM6's directory volume.
// Only exact entries in the prepared map are redirected by the I/O callbacks.
typedef U8 (*Mount)(void *,const void *,void **,unsigned,U8,U8,const void *);
static int mount_overrides;
typedef struct {
    union {char data[16];const char *ptr;};
    size_t length,capacity;
} FolderString;

static FolderString folder_name(const char *name){
    FolderString s={0};
    s.length=text_length(name);
    s.capacity=s.length<16?15:31;
    if(s.length<16)memory_copy(s.data,name,s.length+1);
    else s.ptr=name;
    return s;
}

static int mount_folder(void *fs,Mount mount,const void *label,const char *name,unsigned priority){
    // FM6 stores the short mediapc path inline and the longer roots by pointer.
    FolderString source=folder_name(name),target=folder_name("game:\\media\\");
    void *storage=((void *(*)(size_t))(game+0x12d2a4))(0x50);
    void *folder=storage?((void *(*)(void *,FolderString *,U8))(game+0x57894c))(storage,&source,1):NULL;
    if(!folder)return 0;
    void *ref=NULL;
    ((void *(*)(void **,void *))(game+0x188b1c))(&ref,folder);
    int ok=mount(fs,&target,&ref,priority,0,0,label);
    ((void (*)(void **))(game+0xeee94))(&ref);
    return ok;
}

// FM6 opens the manifest volumes before its first archive mount. The
// indexed media folder must already participate in that initial lookup.
typedef void **(*OpenVolume)(void *,void **,void *,const FolderString *,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
static void **open_volume(void *fs,void **out,void *context,const FolderString *path,
                          uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e){
    static LONG mounted;
    if(!InterlockedCompareExchange(&mounted,1,0)){
        Mount mount=(Mount)(*(void ***)fs)[0x1c0/8];
        FolderString label=folder_name("Extra Options");
        int ok=mount_folder(fs,mount,&label,"game:\\__fm6_mods__\\",0x70000001);
        log_append(ok?"FM6 MODS: media mounted.\r\n":"FM6 MODS: early mount failed.\r\n");
    }
    OpenVolume open=(OpenVolume)(*(void ***)fs)[0x1e8/8];
    return open(fs,out,context,path,a,b,c,d,e);
}

static U8 mount_archive(void *fs,const void *root,void **archive,unsigned priority,U8 a,U8 b,const void *label){
    Mount mount=(Mount)(*(void ***)fs)[0x1c0/8];
    U8 result=mount(fs,root,archive,priority,a,b,label);
    static LONG mounted;
    if(result && !InterlockedCompareExchange(&mounted,1,0)){
        if(mount_overrides){
            int high=mount_folder(fs,mount,label,"game:\\mediaoverride\\",0x7ffffffe);
            int pc=mount_folder(fs,mount,label,"game:\\mediapc\\",0x7ffffffd);
            log_append(high && pc?"FILES: override mounts ready.\r\n":
                                  "FILES: FM6 override folder mount failed.\r\n");
        }
    }
    return result;
}
// Azimuth can rebind the game's imports after mapping. Redirect only the
// call operands, keeping the live import slots as the fallback for stock files.
int fm6_mods_hooks(U8 *base,U8 *slots,int mods,int overrides,int (*stage)(unsigned,const void *,unsigned)){
    static const struct {unsigned offset;void *original,*replacement;unsigned calls[8];} hooks[]={
        {0x101b078,&open2,redirect2,{0x14e7dc,0x241fb9,0x551c8b,0x64666a,0x823177,0xdf0214,0xfff6b5}},
        {0x101afc8,&openw,redirectw,{0x60ae9d,0x639b6a,0x63d216,0x63d535}},
        {0x101ae08,&opena,redirecta,{0x14e925}},
        {0x101b0c0,&attra,attributesa,{0x187943,0x244fb2,0xdf0635}},
        {0x101b0f0,&attrw,attributesw,{0x63ca86}}};
    for(unsigned i=0;i<ARRAY_COUNT(hooks);i++){
        U8 *slot=slots+8*i,*native=base+hooks[i].offset;
        memory_copy(hooks[i].original,&native,8);
        memory_copy(slot,&hooks[i].replacement,8);
        for(unsigned j=0;hooks[i].calls[j];j++){
            unsigned site=hooks[i].calls[j];
            U8 *next=base+site+6;
            int32_t before;
            memory_copy(&before,next-4,4);
            intptr_t delta=(intptr_t)slot-(intptr_t)next;
            int32_t after=(int32_t)delta;
            if(next[-6]!=0xff || next[-5]!=0x15 || next+before!=native ||
               after!=delta || !stage(site+2,&after,4))return 0;
        }
    }
    static const U8 call[]={0xff,0x90,0xc0,0x01,0,0};
    U8 patch[]={0xff,0x15,0,0,0,0};
    U8 *slot=slots+8*ARRAY_COUNT(hooks);
    intptr_t delta=(intptr_t)slot-(intptr_t)(base+0xd5cd13);
    int32_t disp=(int32_t)delta;
    if(delta!=disp || !memory_equal(base+0xd5cd0d,call,6))return 0;
    game=base;
    if(mods && has_strings){
        // Pass the same live path object used for the native file open.
        U8 *stub=slot+8;
        U8 thunk[]={0x4c,0x8d,0x45,0x90,0xff,0x25,0,0,0,0};
        void *fn=read_table;
        memory_copy(stub,thunk,sizeof(thunk));
        memory_copy(stub+sizeof(thunk),&fn,8);
        unsigned site=0x150ce9;
        int32_t old;
        memory_copy(&old,base+site+1,4);
        intptr_t rel=(intptr_t)stub-(intptr_t)(base+site+5);
        int32_t offset=(int32_t)rel;
        if(base[site]!=0xe8 || site+5+old!=0x24237c || offset!=rel ||
           !stage(site+1,&offset,4))return 0;
    }
    // The built-in profile badge also needs the loose volume with no mods.
    mount_overrides=overrides;
    {
        static const U8 expected[]={0xff,0x90,0xe8,0x01,0,0};
        U8 *early=slot+32;
        intptr_t diff=(intptr_t)early-(intptr_t)(base+0xd5c841);
        int32_t operand=(int32_t)diff;
        if(diff!=operand || !memory_equal(base+0xd5c83b,expected,6))return 0;
        OpenVolume open=open_volume;
        memory_copy(early,&open,8);
        memory_copy(patch+2,&operand,4);
        if(!stage(0xd5c83b,patch,6))return 0;
    }
    if(!overrides && !mods)return 1;
    Mount wrapper=mount_archive;
    memory_copy(slot,&wrapper,8);
    memory_copy(patch+2,&disp,4);
    if(!stage(0xd5cd0d,patch,6))return 0;
    return 1;
}

