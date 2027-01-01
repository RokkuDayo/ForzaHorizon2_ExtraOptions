/* FM6 Monument wheel libraries. Only the two Rim Style queries are edited. */
typedef struct { const char *name,*archive; uint16_t paths[8]; } RimDonor;
#include "fm6/rim_assets.h"
#include "shared/addon_wheels.h"
typedef void (*RimLoad)(void *,const char *,void *);

static const RimDonor *rim_find(const RimString *key) {
    if (!key || !key->length || key->length>key->capacity) return NULL;
    const char *s=key->capacity<16 ? key->storage : *(const char *const *)key->storage;
    size_t lo=0,hi=ARRAY_COUNT(rim_donors);
    while (lo<hi) {
        size_t mid=(lo+hi)/2;
        const RimDonor *d=rim_donors+mid;
        int diff=0;
        for (size_t i=0;;++i) {
            unsigned a=i<key->length?(Byte)s[i]:0,b=(Byte)d->name[i];
            if (a>='A' && a<='Z') a+=32;
            if (b>='A' && b<='Z') b+=32;
            diff=(int)a-(int)b;
            if (diff || !a) break;
        }
        if (!diff) return d;
        if (diff<0) hi=mid; else lo=mid+1;
    }
    return NULL;
}

int fm6_authored_wheel(const char *name,size_t length) {
    RimString key={.length=length,.capacity=96};
    memory_copy(key.storage,&name,sizeof(name));
    return rim_find(&key)!=NULL;
}
static const char *rim_key(const RimString *key) {
    if(!key || !key->length || key->length>key->capacity || key->length>=96)return NULL;
    return key->capacity<16?key->storage:*(const char *const *)key->storage;
}

/* Preserve the native price and purchased/installed status expressions. */
static int rim_query(const char *sql,char *out,size_t cap) {
    static const char categories[]="SELECT -1 AS id, WheelCategories.Id AS Category,";
    static const char category_end[]=" ORDER BY DisplayOrder";
    static const char parts[]="SELECT PartTable.PartId AS id, PartTable.IsStock,";
    static const char order[]=" ORDER BY WheelAnnotations.DisplayOrder";
    size_t n=text_length(sql),used=0;
    if (n>=cap) return 0;
#define SEGMENT(p,len) do { size_t k=(len); if (k>=cap-used) return 0; \
    memory_copy(out+used,(p),k); used+=k; } while(0)
#define LITERAL(t) SEGMENT(t,sizeof(t)-1)
    if (n>=sizeof(categories)-1 && memory_equal(sql,categories,sizeof(categories)-1) &&
        memory_equal(sql+n-sizeof(category_end)+1,category_end,sizeof(category_end)-1)) {
        SEGMENT(sql,n-sizeof(category_end)+1);
        LITERAL(" UNION ALL SELECT -1,5,0,5,'All Rim Styles',Description,IconPath,ImagePath,'0','0','0' FROM WheelCategories WHERE Id=2"
                " UNION ALL SELECT -1,6,0,6,'Stock Rim Style',Description,IconPath,ImagePath,'0','0','0' FROM WheelCategories WHERE Id=1");
        LITERAL(category_end);
    } else {
        if (n<sizeof(parts)-1 || !memory_equal(sql,parts,sizeof(parts)-1) ||
            !memory_equal(sql+n-sizeof(order)+1,order,sizeof(order)-1)) return 0;
        const char *end=sql+n-sizeof(order)+1;
        const char *after=text_find_unique(sql,n,"AND 5 = WheelCategories.Id JOIN UpgradeTypes");
        if (after) {
            SEGMENT(sql,after-sql);
            LITERAL("AND WheelCategories.IsStock = 0 ");
            after+=sizeof("AND 5 = WheelCategories.Id ")-1;
            SEGMENT(after,end-after);
            LITERAL(" ORDER BY ManufacturerName COLLATE LOCALIZED_NOCASE, WheelAnnotations.DisplayOrder,List_Wheels.Id");
        } else {
            const char *names=text_find_unique(sql,n,"CASE WHEN PartTable.IsStock = 1 THEN List_CarMake.DisplayName ELSE List_PartManufacturer.");
            const char *status=text_find_unique(sql,n," END AS IconPath,");
            const char *from=text_find_unique(sql,n," FROM Upgrades JOIN ");
            const char *tail=text_find_unique(sql,n,"AND 6 = WheelCategories.Id JOIN UpgradeTypes");
            if (!names || !status || !from || !tail || names>=status || status>=from || from>=tail || tail>=end) return 0;
            status+=sizeof(" END AS IconPath,")-1;
            tail+=sizeof("AND 6 = WheelCategories.Id ")-1;
            SEGMENT(sql,names-sql);
            LITERAL("StockMake.DisplayName AS ManufacturerName,StockCar.DisplayName AS Name,"
                    "StockMake.IconPath AS LogoPath,'The stock rim from another vehicle.' AS Description,"
                    "StockMake.IconPath AS IconPath,");
            SEGMENT(status,from-status);
            LITERAL(" FROM Upgrades JOIN (SELECT 43 AS PartEnum,ID AS PartId,1 AS IsException,0 AS IsStock,"
                    "1 AS Level,PartManufacturerID AS ManufacturerId,Price FROM List_Wheels WHERE IsStock=1"
                    " AND MediaName COLLATE NOCASE!='NUL_Car_00') AS PartTable ON Upgrades.Level IN (1,-1)"
                    " JOIN List_Wheels ON List_Wheels.Id=PartTable.PartId"
                    " JOIN Data_Car AS StockCar ON StockCar.StockWheelID=PartTable.PartId"
                    " JOIN List_CarMake AS StockMake ON StockMake.ID=StockCar.MakeID ");
            SEGMENT(tail,end-tail);
            LITERAL(" ORDER BY ManufacturerName COLLATE LOCALIZED_NOCASE,StockCar.Year,StockCar.ID,List_Wheels.ID");
        }
    }
#undef LITERAL
#undef SEGMENT
    out[used]=0;
    return 1;
}
static void rim_load(void *collection,const char *sql,void *database) {
    RimLoad load=(RimLoad)(image+0x343d44);
    char *buffer=HeapAlloc(GetProcessHeap(),0,8192);
    int edited=buffer && sql && rim_query(sql,buffer,8192);
    load(collection,edited?buffer:sql,database);
    if (buffer) HeapFree(GetProcessHeap(),0,buffer);
}

static RimString *rim_archive(RimString *out,const void *prefix,const RimString *key,unsigned native) {
    const RimDonor *d=rim_find(key);
    const char *name=d?NULL:rim_key(key);
    const char *donor=name?addon_wheels_donor(name,key->length):NULL;
    if(donor){
        char archive[128]="game:\\media\\cars\\";
        memory_copy(archive+sizeof("game:\\media\\cars\\")-1,donor,text_length(donor)+1);
        return ((RimString *(*)(RimString *,const char *))(image+0x12c0f4))(out,archive);
    }
    if (d) return ((RimString *(*)(RimString *,const char *))(image+0x12c0f4))(out,d->archive);
    return ((RimString *(*)(RimString *,const void *,const RimString *))(image+native))(out,prefix,key);
}
static RimString *rim_text(RimString *out,const void *prefix,const RimString *key) {
    return rim_archive(out,prefix,key,0x1acadc);
}
static RimString *rim_string(RimString *out,const void *prefix,const RimString *key) {
    return rim_archive(out,prefix,key,0x185c88);
}
static Byte rim_models(Byte *part,const RimString *key) {
    const RimDonor *d=rim_find(key);
    RimString *current=(RimString *)(part+0x188);
    const char *name=d?NULL:rim_key(key),*dynamic[8];
    if ((!d && (!name || !addon_wheels_paths(name,key->length,dynamic,dynamic+4))) || ((Byte (*)(RimString *,const RimString *))(image+0x1886c0))(current,key))
        return ((Byte (*)(Byte *,const RimString *))(image+0xda9468))(part,key);
    void *fs=*(void **)(image+0x1d78ff8);
    RimString paths[8];
    int ao=1;
    for (unsigned i=0;i<8;++i) {
        const char *path=d?rim_paths[d->paths[i]]:dynamic[i];
        paths[i]=(RimString){.length=text_length(path),.capacity=text_length(path)};
        memory_copy(paths[i].storage,&path,sizeof(path));
        if (!*path || !fs || !((Byte (*)(void *,RimString *))(*(void ***)fs)[0xe0/8])(fs,paths+i)) {
            if (i<4) return ((Byte (*)(Byte *))(*(void ***)part)[1])(part);
            ao=0;
        }
    }
    ((RimString *(*)(RimString *,const RimString *))(image+0x129b88))(current,key);
    part[0x180]=!ao;
    return ((Byte (*)(Byte *,RimString *,RimString *))(image+0xdaa538))(part,paths,paths+4);
}

/* The purchase dialog's part getter wraps Name as literal text (CA631A).
   Keep the database reference intact for the carousel and use the same
   localized string constructor as FM6's LOCALIZED_NOCASE comparator here. */
static void **rim_part_name(Byte *page,void **out,int index) {
    if (*(int *)(page+0x4a0)==6 && index>=0) {
        Byte *collection=*(Byte **)(page+0x3b8);
        void *rows=collection?*(void **)(collection+0xa0):NULL;
        if (rows) {
            RimString field={"Name",4,15};
            typedef const RimString *(*Field)(void *,int,const RimString *,int);
            const RimString *value=((Field)(*(void ***)rows)[0x78/8])(rows,index,&field,0);
            if (value && value->length>=3 && value->length<=22 && value->length<=value->capacity) {
                const char *s=value->capacity<16?value->storage:*(const char *const *)value->storage;
                if (s && s[0]=='_' && s[1]=='&') {
                    size_t i=2;
                    while (i<value->length && s[i]>='0' && s[i]<='9') ++i;
                    if (i==value->length)
                        return ((void **(*)(void **,const RimString *))(image+0x186160))(out,value);
                }
            }
        }
    }
    return ((void **(*)(Byte *,void **,int))(image+0xca62b0))(page,out,index);
}

static int setup_rims(void) {
    static const unsigned name_slots[]={0x1b65f98,0x1b9b688};
    uintptr_t original=(uintptr_t)(image+0xca62b0),replacement=(uintptr_t)rim_part_name;
    for (unsigned i=0;i<ARRAY_COUNT(name_slots);++i)
        if (!matches(name_slots[i],&original,8) || !stage(name_slots[i],&replacement,8)) return 0;
    static const struct { unsigned site,target; void *hook; } calls[]={
        {0xcb5d3d,0x343d44,rim_load},{0xcb6500,0x343d44,rim_load},
        {0x3447ea,0x1acadc,rim_text},{0x988cd0,0x185c88,rim_string},{0xe69526,0x185c88,rim_string},
        {0x99eca7,0xda9468,rim_models},{0xdc0128,0xda9468,rim_models},
        /* Bypass only the three diameter menu checks. */
        {0xca5995,0xca4544,NULL},{0xcad291,0xca4544,NULL},{0xcad74b,0xca4544,NULL}
    };
    for (unsigned i=0;i<ARRAY_COUNT(calls);++i) {
        unsigned site=calls[i].site;
        int32_t relative=(int32_t)(calls[i].target-site-5);
        Byte call[5]={0xe8};
        memory_copy(call+1,&relative,4);
        if (!matches(site,call,5)) return 0;
        if (calls[i].hook) {
            Byte *stub=relay+448+i*16;
            intptr_t delta=(intptr_t)stub-(intptr_t)(image+site+5);
            if (delta!=(int32_t)delta) return 0;
            jump(stub,calls[i].hook);
            memory_copy(call+1,&delta,4);
        } else memory_copy(call,"\x31\xc0\x90\x90\x90",5);
        if (!stage(site,call,5)) return 0;
    }
    return 1;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_test_rims(const char *sql,char *out,size_t cap) {
    return rim_query(sql,out,cap);
}
#endif
