#include "shared/addon_xml.h"
#include "shared/addons.h"
#include "shared/support.h"
#include "shared/logging.h"
#include <msxml6.h>

// Use the system MSXML6 DOM. No COM object crosses threads or survives a merge.
typedef IXMLDOMDocument2 Doc;
typedef IXMLDOMNode Node;
typedef IXMLDOMNamedNodeMap Attrs;
static const GUID clsid={0x88d96a05,0xf192,0x11d4,{0xa6,0x5f,0,0x40,0x96,0x32,0x51,0xe5}};
static const GUID iid={0x2933bf95,0x7b36,0x11d2,{0xb2,0x0e,0,0xc0,0x4f,0x98,0x3e,0x60}};
static HRESULT (WINAPI *init_com)(void *,DWORD);
static void (WINAPI *end_com)(void);
static HRESULT (WINAPI *create_com)(const GUID *,IUnknown *,DWORD,const GUID *,void **);
static BSTR (WINAPI *alloc_bstr)(const wchar_t *,UINT);
static void (WINAPI *free_bstr)(BSTR);
static int dom_ready(void) {
    static HMODULE ole,automation;
    if (!ole) ole=LoadLibraryExW(L"ole32.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!automation) automation=LoadLibraryExW(L"oleaut32.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ole || !automation) return 0;
    init_com=(void*)GetProcAddress(ole,"CoInitializeEx");
    end_com=(void*)GetProcAddress(ole,"CoUninitialize");
    create_com=(void*)GetProcAddress(ole,"CoCreateInstance");
    alloc_bstr=(void*)GetProcAddress(automation,"SysAllocStringLen");
    free_bstr=(void*)GetProcAddress(automation,"SysFreeString");
    return init_com && end_com && create_com && alloc_bstr && free_bstr;
}
#define DROP(x) do { if(x) (x)->lpVtbl->Release(x); } while(0)
#define EQ(a,b) ((a) && !lstrcmpW((a),(b)))
#define NS L"urn:extra-options"
static void *allocate_xml(size_t n){return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,n);}
static void discard(void *p){if(p)HeapFree(GetProcessHeap(),0,p);}
static wchar_t *buffer(void){return allocate_xml(PATH_CAPACITY*sizeof(wchar_t));}
static BSTR str(const wchar_t *s){return alloc_bstr(s,lstrlenW(s));}
// Both readers supply a NUL-terminated buffer. Reject embedded NULs.
static BSTR xml_utf8(const char *data,unsigned n) {
    if (text_length(data)!=n) return NULL;
    unsigned skip=n>=3 && memory_equal(data,"\xef\xbb\xbf",3)?3:0;
    int len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data+skip,n-skip,NULL,0);
    BSTR result=len>0?alloc_bstr(NULL,len):NULL;
    if (result) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data+skip,n-skip,result,len);
    return result;
}
#include "shared/addon_xml_zip.h"

static BSTR file_text(const wchar_t *path) {
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE)return NULL;
    LARGE_INTEGER size;
    BSTR result=NULL;
    if(GetFileSizeEx(h,&size) && size.QuadPart>0 && size.QuadPart<=XML_LIMIT){
        DWORD n=size.LowPart,read;
        char *data=allocate_xml(n+1);
        if(data && ReadFile(h,data,n,&read,NULL) && read==n) result=xml_utf8(data,n);
        discard(data);
    }
    CloseHandle(h);
    return result;
}
static Doc *parse(BSTR data){
    Doc *doc=NULL;
    if(!data || FAILED(create_com(&clsid,NULL,CLSCTX_INPROC_SERVER,&iid,(void**)&doc)))return NULL;
    doc->lpVtbl->put_async(doc,VARIANT_FALSE);
    doc->lpVtbl->put_validateOnParse(doc,VARIANT_FALSE);
    doc->lpVtbl->put_resolveExternals(doc,VARIANT_FALSE);
    // MSXML6 prohibits DTDs by default. Keep that restriction explicit.
    VARIANT v;
    V_VT(&v)=VT_BOOL; V_BOOL(&v)=VARIANT_TRUE;
    BSTR key=str(L"ProhibitDTD");
    VARIANT_BOOL ok=0;
    if(key && SUCCEEDED(doc->lpVtbl->setProperty(doc,key,v)))
        doc->lpVtbl->loadXML(doc,data,&ok);
    free_bstr(key);
    if(!ok){DROP(doc);return NULL;}
    return doc;
}
static Node *root_node(Doc *doc){
    IXMLDOMElement *e=NULL;
    if(doc)doc->lpVtbl->get_documentElement(doc,&e);
    return (Node*)e;
}
static Node *child(Node *parent,Node *prev){
    Node *n=NULL;
    if(prev){prev->lpVtbl->get_nextSibling(prev,&n);DROP(prev);}
    else parent->lpVtbl->get_firstChild(parent,&n);
    while(n){
        DOMNodeType t=NODE_INVALID;
        n->lpVtbl->get_nodeType(n,&t);
        if(t==NODE_ELEMENT)break;
        Node *next=NULL;n->lpVtbl->get_nextSibling(n,&next);DROP(n);n=next;
    }
    return n;
}
static BSTR name_of(Node *n){BSTR s=NULL;n->lpVtbl->get_nodeName(n,&s);return s;}
static BSTR value_of(Node *n){BSTR s=NULL;n->lpVtbl->get_text(n,&s);return s;}
static BSTR attr(Node *n,const wchar_t *name){
    Attrs *a=NULL;Node *item=NULL;BSTR key=str(name),s=NULL;
    n->lpVtbl->get_attributes(n,&a);
    if(a && key)a->lpVtbl->getNamedItem(a,key,&item);
    if(item)s=value_of(item);
    DROP(item);DROP(a);free_bstr(key);return s;
}
static int put(Node *node,BSTR key,BSTR val){
    static const GUID element={0x2933bf86,0x7b36,0x11d2,{0xb2,0x0e,0,0xc0,0x4f,0x98,0x3e,0x60}};
    IXMLDOMElement *e=NULL;
    if(FAILED(node->lpVtbl->QueryInterface(node,&element,(void**)&e)))return 0;
    VARIANT v; V_VT(&v)=VT_BSTR;V_BSTR(&v)=val;
    int ok=key && val && SUCCEEDED(e->lpVtbl->setAttribute(e,key,v));
    DROP(e);return ok;
}
static int same_tag(Node *node,BSTR tag){
    BSTR actual=name_of(node);int ok=EQ(actual,tag);free_bstr(actual);return ok;
}
static int remap(Node *n,unsigned mod,const wchar_t *field){
    BSTR ordinal=attr(n,field);
    if(!ordinal)return 1;
    if(EQ(ordinal,L"-1")){free_bstr(ordinal);return 1;}
    uint64_t id=0;int valid=*ordinal!=0;
    for(wchar_t *p=ordinal;*p && valid;++p){
        if(*p<'0'||*p>'9'){valid=0;break;}
        id=id*10+(*p-'0');valid=id<=UINT32_MAX;
    }
    free_bstr(ordinal);
    if(!valid)return 0;
    unsigned mapped=addon_ids_lookup(mod,"Data_Car","Id",(unsigned)id);
    wchar_t buf[12],*p=buf+11;*p=0;
    do{*--p='0'+mapped%10;mapped/=10;}while(mapped);
    BSTR k=str(field),v=str(p);int ok=put(n,k,v);
    free_bstr(k);free_bstr(v);return ok;
}
// Literal attribute matching, never evaluate mod-supplied XPath.
static int matches(Node *n,Node *patch,const wchar_t *keys,const wchar_t *anchor){
    if(!keys || !*keys)return !anchor;
    while(*keys){
        const wchar_t *end=keys;
        while(*end && *end!=',')++end;
        const wchar_t *stop=anchor;
        if(anchor)while(*stop && *stop!=',')++stop;
        BSTR k=alloc_bstr(keys,end-keys);
        if(!k || !*k){free_bstr(k);return -1;}
        BSTR wanted=anchor?alloc_bstr(anchor,stop-anchor):attr(patch,k);
        BSTR found=attr(n,k);
        int ok=!wanted?-1:found && EQ(wanted,found);
        free_bstr(k);free_bstr(wanted);free_bstr(found);
        if(ok!=1)return ok;
        if(anchor && (!!*end!=!!*stop))return -1;
        if(!*end)break;
        keys=end+1;if(anchor)anchor=stop+1;
        if(!*keys)return -1;
    }
    return 1;
}

static int merge_children(Doc *,Node *,Node *,unsigned,unsigned,int);
static int copy_values(Node *into,Node *from){
    Attrs *attrs=NULL;
    if(FAILED(from->lpVtbl->get_attributes(from,&attrs)) || !attrs)return 0;
    int ok=1;Node *item=NULL;
    while(ok && attrs->lpVtbl->nextNode(attrs,&item)==S_OK){
        BSTR k=name_of(item),v=value_of(item);
        if(!k)ok=0;
        else if(EQ(k,L"xmlns:eo"))ok=EQ(v,NS);
        else if(k[0]=='e' && k[1]=='o' && k[2]==':'){
            BSTR uri=NULL;item->lpVtbl->get_namespaceURI(item,&uri);
            ok=EQ(uri,NS) && (EQ(k,L"eo:key") || EQ(k,L"eo:op") || EQ(k,L"eo:copyFrom") || EQ(k,L"eo:target"));
            free_bstr(uri);
        }else ok=put(into,k,v);
        free_bstr(k);free_bstr(v);DROP(item);item=NULL;
    }
    DROP(attrs);return ok;
}
static int merge_one(Doc *doc,Node *parent,Node *p,unsigned mod,unsigned depth,int thumbs){
    BSTR tag=name_of(p),op=attr(p,L"eo:op"),key=attr(p,L"eo:key");
    BSTR copy=attr(p,L"eo:copyFrom"),target=attr(p,L"eo:target");
    Node *match=NULL,*donor=NULL,*out=NULL,*after=NULL,*result=NULL;
    int ok=0,thumb=thumbs && depth==1 && EQ(tag,L"Thumb");
    int append=EQ(op,L"append"),before=EQ(op,L"insertBefore"),insert=before||EQ(op,L"insertAfter");
    int replace=EQ(op,L"replace"),remove=EQ(op,L"remove"),update=EQ(op,L"update");
    if(!tag || (op && !append && !insert && !replace && !remove && !update && !EQ(op,L"upsert")))goto done;
    if(thumbs && !thumb)goto done;
    if(insert!=!!target || (copy && (!thumb || remove)))goto done;
    if(thumb){
        if(!remap(p,mod,L"ordinal"))goto done;
        if(!key)key=str(L"ordinal,size");
        if(!EQ(key,L"ordinal,size") || matches(p,p,L"ordinal,size",NULL)!=1)goto done;
        BSTR size=attr(p,L"size");int valid=EQ(size,L"big")||EQ(size,L"small");free_bstr(size);
        if(!valid)goto done;
    }
    if(!key && EQ(tag,L"GlobalEvent"))key=str(L"ReferenceName");
    if(!key && (EQ(tag,L"CarWithNoWipers")||EQ(tag,L"CarWithSoftTop")))key=str(L"EngineName");
    if(key && (!*key || (!insert && matches(p,p,key,NULL)!=1)))goto done;
    if(!append || copy){
        for(Node *n=child(parent,NULL);n;n=child(parent,n)){
            if(!same_tag(n,tag))continue;
            if(copy){
                BSTR ord=attr(n,L"ordinal");int yes=EQ(ord,copy) && matches(n,p,L"size",NULL)==1;
                free_bstr(ord);
                if(yes){if(donor){DROP(n);goto done;}donor=n;n->lpVtbl->AddRef(n);}
            }
            if(append)continue;
            int yes=matches(n,p,key,target);
            if(yes<0 || (yes && match)){DROP(n);goto done;}
            if(yes){match=n;n->lpVtbl->AddRef(n);}
        }
    }
    if(copy && !donor)goto done;
    if(remove){
        ok=!match || SUCCEEDED(parent->lpVtbl->removeChild(parent,match,&result));goto done;
    }
    if(!match && (insert || update || replace))goto done;
    if(donor)donor->lpVtbl->cloneNode(donor,VARIANT_TRUE,&out);
    else if(match && !replace && !insert){out=match;out->lpVtbl->AddRef(out);}
    else doc->lpVtbl->createElement(doc,tag,(IXMLDOMElement**)&out);
    if(!out || !copy_values(out,p) || !merge_children(doc,out,p,mod,depth+1,thumbs))goto done;
    if(thumb){
        static const wchar_t *const fields[]={L"posx",L"posy",L"posz",L"facex",L"facey",L"facez",L"fov",L"roll"};
        for(unsigned i=0;i<ARRAY_COUNT(fields);++i){
            BSTR v=attr(out,fields[i]);int present=v && *v;free_bstr(v);
            if(!present)goto done;
        }
    }
    if(match==out)ok=1;
    else if(insert){
        if(!before)match->lpVtbl->get_nextSibling(match,&after);
        if(before || after){
            VARIANT ref;V_VT(&ref)=VT_DISPATCH;V_DISPATCH(&ref)=(IDispatch*)(before?match:after);
            ok=SUCCEEDED(parent->lpVtbl->insertBefore(parent,out,ref,&result));
        }else ok=SUCCEEDED(parent->lpVtbl->appendChild(parent,out,&result));
    }else if(match)ok=SUCCEEDED(parent->lpVtbl->replaceChild(parent,out,match,&result));
    else ok=SUCCEEDED(parent->lpVtbl->appendChild(parent,out,&result));
done:
    DROP(after);DROP(result);DROP(out);DROP(match);DROP(donor);
    free_bstr(tag);free_bstr(op);free_bstr(key);free_bstr(copy);free_bstr(target);
    return ok;
}
static int merge_children(Doc *doc,Node *into,Node *from,unsigned mod,unsigned depth,int thumbs){
    if(depth>64)return 0;
    Node *p=child(from,NULL);
    if(!p){
        BSTR v=value_of(from);
        int ok=!v || !*v || SUCCEEDED(into->lpVtbl->put_text(into,v));
        free_bstr(v);return ok;
    }
    for(;p;p=child(from,p)){
        if(!merge_one(doc,into,p,mod,depth,thumbs)){DROP(p);return 0;}
    }
    return 1;
}
static BSTR apply(BSTR base,BSTR patch,unsigned mod){
    Doc *doc=parse(base),*changes=parse(patch);
    Node *a=root_node(doc),*b=root_node(changes);
    BSTR output=NULL;
    if(a && b){
        BSTR tag=name_of(a);
        if(tag && same_tag(b,tag) && copy_values(a,b) &&
           merge_children(doc,a,b,mod,1,EQ(tag,L"Thumbnails")))
            doc->lpVtbl->get_xml(doc,&output);
        free_bstr(tag);
    }
    DROP(a);DROP(b);DROP(doc);DROP(changes);
    return output;
}

// The caller only enters here for a mod that may supply <relative>.patch.
// A later complete file resets the base just as a normal volume override would.
static SRWLOCK xml_lock=SRWLOCK_INIT;
static LONG database_ready;
typedef struct XmlCache {
    struct XmlCache *next;
    unsigned revision,mod;
    wchar_t *path;
    wchar_t relative[];
} XmlCache;
static XmlCache *cache;
static void clear_cache(LONG ready){
    AcquireSRWLockExclusive(&xml_lock);
    while(cache){
        XmlCache *entry=cache;
        cache=entry->next;
        discard(entry->path);
        discard(entry);
    }
    InterlockedExchange(&database_ready,ready);
    ReleaseSRWLockExclusive(&xml_lock);
}
void addon_xml_reset(void){clear_cache(0);}
void addon_xml_database_ready(void){
    // Discard provisional startup results even when the database was rejected.
    if(!InterlockedCompareExchange(&database_ready,0,0))clear_cache(1);
}
int addon_xml_early_audio(unsigned mod){
    return !InterlockedCompareExchange(&database_ready,0,0) && addons_database_document(mod)!=NULL;
}
static int eligible(unsigned mod,int audio){
    return addons_media_active(mod) || (audio && addon_xml_early_audio(mod));
}
static void report_path(const char *msg,const wchar_t *path){
    char *utf8=allocate_xml(PATH_CAPACITY);
    log_append(msg);
    if(utf8 && WideCharToMultiByte(CP_UTF8,0,path,-1,utf8,PATH_CAPACITY,NULL,NULL))log_append(utf8);
    log_append("\r\n");discard(utf8);
}
static int exists_file(const wchar_t *path){
    DWORD attrs=GetFileAttributesW(path);
    return attrs!=INVALID_FILE_ATTRIBUTES && !(attrs&FILE_ATTRIBUTE_DIRECTORY);
}
static wchar_t *save_xml(BSTR data){
    int size=WideCharToMultiByte(CP_UTF8,0,data,-1,NULL,0,NULL,NULL);
    if(size<2 || size>XML_LIMIT)return NULL;
    char *bytes=allocate_xml(size);
    wchar_t *folder=buffer(),*path=buffer(),*temp=buffer();
    int ok=0;
    if(!bytes || !folder || !path || !temp ||
        !WideCharToMultiByte(CP_UTF8,0,data,-1,bytes,size,NULL,NULL) ||
        !addons_cache_folder(folder,addons_is_fm6()?L"fm6-xml":addons_is_fm5()?L"fm5-xml":addons_is_fh2ff()?L"fh2ff-xml":L"fh2-xml"))goto end;
    uint64_t hash=UINT64_C(14695981039346656037);
    for(int i=0;i<size-1;i++)hash=(hash^(unsigned char)bytes[i])*UINT64_C(1099511628211);
    wchar_t name[]=L"0000000000000000.xml";
    for(int i=0;i<16;i++,hash>>=4)name[i]=L"0123456789abcdef"[hash&15];
    if(!path_join(path,folder,name))goto end;
    if(exists_file(path)){
        BSTR old=file_text(path);
        ok=old && lstrlenW(old)==lstrlenW(data) && memory_equal(old,data,lstrlenW(data)*sizeof(wchar_t));
        free_bstr(old);if(ok)goto end;
    }
    if(lstrlenW(folder)>MAX_PATH-15 || !GetTempFileNameW(folder,L"xml",0,temp))goto end;
    HANDLE h=CreateFileW(temp,GENERIC_WRITE,0,NULL,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h!=INVALID_HANDLE_VALUE){
        DWORD written;
        ok=WriteFile(h,bytes,size-1,&written,NULL) && written==(DWORD)size-1;
        CloseHandle(h);
        ok=ok && MoveFileExW(temp,path,MOVEFILE_REPLACE_EXISTING);
    }
    if(!ok)DeleteFileW(temp);
end:
    discard(bytes);discard(folder);discard(temp);
    if(!ok){discard(path);return NULL;}
    return path;
}
// Scan the effective catalog once. Explicit entries take precedence over defaults.
int addon_xml_catalog(const wchar_t *base,AddonContent *items,unsigned count,wchar_t **output){
    *output=NULL;
    if(!count)return 1;
    if(!dom_ready())return 0;
    HRESULT hr=init_com(NULL,COINIT_MULTITHREADED);
    if(FAILED(hr) && hr!=RPC_E_CHANGED_MODE)return 0;
    BSTR xml=file_text(base),key=str(L"MediaName");
    Doc *doc=xml?parse(xml):NULL;
    Node *root=root_node(doc);
    int changed=0,ok=root && same_tag(root,L"ContentManifest") && key;
    if(ok)for(Node *n=child(root,NULL);n;n=child(root,n)){
        if(!same_tag(n,L"Content"))continue;
        BSTR type=attr(n,L"Type"),name=attr(n,L"MediaName");
        if(type && name)for(unsigned i=0;i<count;i++){
            AddonContent *item=items+i;
            if(!lstrcmpiW(type,item->type) &&
               CompareStringOrdinal(name,-1,item->name,item->length,TRUE)==CSTR_EQUAL)item->present=1;
        }
        free_bstr(type);free_bstr(name);
    }
    for(unsigned i=0;ok && i<count;i++){
        if(items[i].present)continue;
        BSTR fragment=str(items[i].template_xml),name=alloc_bstr(items[i].name,items[i].length);
        Doc *model=fragment?parse(fragment):NULL;
        Node *entry=root_node(model);
        ok=entry && put(entry,key,name) && merge_one(doc,root,entry,0,1,0);
        DROP(entry);DROP(model);free_bstr(fragment);free_bstr(name);
        changed=1;
    }
    if(ok && changed){
        BSTR result=NULL;
        ok=SUCCEEDED(doc->lpVtbl->get_xml(doc,&result)) && result && (*output=save_xml(result));
        free_bstr(result);
    }
    DROP(root);DROP(doc);free_bstr(xml);free_bstr(key);
    if(SUCCEEDED(hr))end_com();
    return ok;
}

static wchar_t *build_xml(unsigned top,const wchar_t *relative){
    wchar_t *path=buffer(),*media=buffer(),*output=NULL;
    int audio=!lstrcmpiW(relative,L"audio\\AudioGlobals.xml");
    const wchar_t *folder=addons_media_folder(top);
    if(!path || !media || !folder || !path_join(path,folder,relative))goto end;
    size_t len=lstrlenW(path);
    if(len+7>PATH_CAPACITY)goto end;
    lstrcpyW(path+len,L".patch");
    if(!exists_file(path))goto end;
    if(!dom_ready()){log_append("XML: Windows XML support unavailable.\r\n");goto end;}
    HRESULT hr=init_com(NULL,COINIT_MULTITHREADED);
    if(FAILED(hr) && hr!=RPC_E_CHANGED_MODE)goto end;
    BSTR data=NULL;
    int changed=0;
    int base_seen=0;
    for(unsigned i=0;i<=top;++i){
        folder=addons_media_folder(i);
        if(!folder || !eligible(i,audio) || !path_join(path,folder,relative))continue;
        if(exists_file(path)){base_seen=1;free_bstr(data);data=file_text(path);changed=0;}
        len=lstrlenW(path);
        if(len+7>PATH_CAPACITY)continue;
        lstrcpyW(path+len,L".patch");
        if(!exists_file(path))continue;
        BSTR patch=file_text(path);
        if (!base_seen) {
            base_seen=1;
            /* FM6 installs the catalog at the volume root. Mod patches still live under media. */
            if (addons_is_fm6() && !lstrcmpiW(relative,L"ContentManifest.xml")) {
                if (path_join(path,addons_content_directory(),relative)) data=file_text(path);
            } else if (path_join(media,addons_content_directory(),L"media") && path_join(path,media,relative)) {
                data=file_text(path);
                if (!data && !exists_file(path)) data=archived_xml(media,relative,path);
            }
            path_join(path,folder,relative);
            lstrcpyW(path+len,L".patch");
        }
        BSTR merged=apply(data,patch,i);
        free_bstr(patch);
        if(!merged){report_path("XML: rejected patch or missing base: ",path);continue;}
        free_bstr(data);data=merged;changed=1;
        report_path("XML: applied ",path);
    }
    if(changed){
        output=save_xml(data);
        if(!output)report_path("XML: could not cache ",relative);
    }
    free_bstr(data);
    if(SUCCEEDED(hr))end_com();
end:
    discard(media);discard(path);return output;
}
wchar_t *addon_xml_path(unsigned mod,const wchar_t *relative){
    size_t n=lstrlenW(relative);
    if(n<5 || n>=PATH_CAPACITY || lstrcmpiW(relative+n-4,L".xml"))return NULL;
    // Path separators vary between the native open and attributes callbacks.
    wchar_t *normalized=NULL;
    for(size_t i=0;i<n;i++)if(relative[i]=='/'){
        normalized=allocate_xml((n+1)*sizeof(wchar_t));
        if(!normalized)return NULL;
        lstrcpyW(normalized,relative);
        for(;i<n;i++)if(normalized[i]=='/')normalized[i]='\\';
        relative=normalized;
        break;
    }
    unsigned rev=addons_media_revision();
    wchar_t *result=NULL;
    AcquireSRWLockExclusive(&xml_lock);
    XmlCache *entry=cache;
    while(entry && (entry->revision!=rev || entry->mod!=mod || lstrcmpiW(entry->relative,relative)))entry=entry->next;
    if(!entry){
        entry=allocate_xml(sizeof(*entry)+(n+1)*sizeof(wchar_t));
        if(entry){
            entry->mod=mod;entry->revision=rev;
            lstrcpyW(entry->relative,relative);
            entry->path=build_xml(mod,entry->relative);
            entry->next=cache;cache=entry;
        }
    }
    if(entry && entry->path){
        result=allocate_xml((lstrlenW(entry->path)+1)*sizeof(wchar_t));
        if(result)lstrcpyW(result,entry->path);
    }
    ReleaseSRWLockExclusive(&xml_lock);
    discard(normalized);
    return result;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int EoTestXml(unsigned mod,const wchar_t *relative,wchar_t *out){
    wchar_t *p=addon_xml_path(mod,relative);
    if(!p)return 0;
    lstrcpyW(out,p);discard(p);return 1;
}
#endif
