"""Private native page URI/ownership, pause input and reset routing fixtures.
No game entry point, real UI rendering, live input or personal saves are used.
"""
import ctypes as c,json,sys,zipfile,re
from pathlib import Path
from xml.etree import ElementTree as ET
root=Path(__file__).resolve().parents[5]
sys.path.insert(0,str(root/'work/current/source/development/tests'))
from test_media_overrides import NativeFiles
base=Path(__file__).resolve().parents[1];scratch=root/'.build/weather-party';scratch.mkdir(exist_ok=True)
n=NativeFiles(root/'work/validation/current/test-proxy.dll',Path('E:/Games/Forza Horizon 2/Mount/Forza_Durango_Release_Final.exe'),scratch)
n.apply(1);v=c.c_void_p;image=n.image
plugin=c.WinDLL(str(base/'build/EO_WeatherControl-test.dll'))
for name,args,result in [('WeatherTestBind',[v],None),('WeatherTestTime',[c.c_ulonglong],None),('WeatherTestOpen',[v],None),('WeatherTestReset',[v],None),('WeatherTestInput',[v,c.c_int],None),('WeatherTestPage',[],v),('WeatherTestInstallMenu',[],c.c_int),('WeatherTestFocus',[c.c_int],None),('WeatherTestKey',[c.c_int],None),('WeatherTestConfig',[c.c_wchar_p],None),('WeatherTestValue',[c.c_int],c.c_int),('WeatherTestBinding',[c.c_wchar_p],None)]:
 f=getattr(plugin,name);f.argtypes=args;f.restype=result
plugin.WeatherTestBind(image)
page=n.allocate(0x800);behavior=n.allocate(0x100);n.pointer(page+0x310,behavior);c.c_ubyte.from_address(behavior+0x78).value=1
manager=n.allocate(0x80);context=n.allocate(0x80);n.pointer(image+0x34c0f40,manager);c.c_int.from_address(context+0x60).value=2
n.stub(0x2129a0,v,[v,v],lambda m,out:(n.pointer(out,context),n.pointer(out+8,None),out)[-1])
dialogs=[];shown=[];deleted=[];native_resets=[];refresh=[]
n.stub(0x257730,None,[v],deleted.append)
def factory(out):
 p=n.allocate(0x500);n.pointer(p,image+0x2e60370);c.c_long.from_address(p+0x10).value=1
 c.c_size_t.from_address(p+0x250+24).value=7
 dialogs.append(p);n.pointer(out,p);return out
n.stub(0xb11e30,v,[v],factory)
screens=n.allocate(0x20);table=n.allocate(0x200);n.pointer(screens,table)
n.stub(0x1412fe0,v,[],lambda:screens)
def show(m,parent,child):
 assert m==screens and parent==page
 c.c_long.from_address(child+0x10).value+=1;n.pointer(parent+0x2a0,child);shown.append(child)
n.stub(0x500100,None,[v,v,v],show);n.pointer(table+0x1d8,image+0x500100)
n.stub(0x500120,None,[v],lambda p:None);n.pointer(image+0x2e14310,image+0x500120);n.pointer(image+0x2e14350,image+0x500120)
n.stub(0x500140,None,[v],native_resets.append);n.pointer(image+0x2e60900,image+0x500140)
n.stub(0xcf9c60,None,[v,v],lambda p,prop:refresh.append((p,prop)))
assert plugin.WeatherTestInstallMenu()
# Same native visibility property and enum boxing used by UI page transitions.
visibility_key=n.allocate(16);n.pointer(image+0x36a47b0,visibility_key)
opacity_key=n.allocate(16);n.pointer(image+0x36a5a08,opacity_key)
c.c_long.from_address(page+0x10).value=1
root_visual=n.allocate(0x80);c.c_long.from_address(root_visual+0x10).value=1
visibility={};opacity={};visibility_changes=[];names_consumed=[];unset_reads=[]
def make_name(out,text):
 assert text
 obj=n.allocate(0x40);c.c_long.from_address(obj+0x10).value=1
 buf=c.create_unicode_buffer(text);n.allocations.append(buf);n.pointer(obj+0x28,c.addressof(buf));n.pointer(out,obj);return out
def find_visual(name,p):
 assert p==page
 obj=v.from_address(name).value
 assert c.wstring_at(v.from_address(obj+0x28).value)=='LayoutRoot'
 c.c_long.from_address(obj+0x10).value-=1;names_consumed.append(obj)
 return root_visual
n.stub(0x13fe8e0,v,[v,c.c_wchar_p],make_name);n.stub(0xc63120,v,[v,v],find_visual)
def boxed_visibility(out,value):
 box=n.allocate(0x30);c.c_long.from_address(box+0x10).value=1
 c.c_int.from_address(box+0x28).value=c.c_int.from_address(value).value;n.pointer(out,box);return out
def get_visibility(obj,out,key):
 assert obj==root_visual and key in [visibility_key,opacity_key]
 values=opacity if key==opacity_key else visibility
 if obj not in values:
  unset_reads.append(key);n.pointer(out,None);return out
 val=(c.c_float if key==opacity_key else c.c_int)(values[obj]);return boxed_visibility(out,c.addressof(val))
def set_visibility(obj,key,box):
 assert obj==root_visual and key in [visibility_key,opacity_key]
 if key==opacity_key:opacity[obj]=c.c_float.from_address(box+0x28).value
 else:
  visibility[obj]=c.c_int.from_address(box+0x28).value;visibility_changes.append((obj,visibility[obj]))
n.stub(0x336a10,v,[v,v],boxed_visibility);n.stub(0x336ac0,v,[v,v],boxed_visibility)
n.stub(0x15e0f10,v,[v,v,v],get_visibility)
n.stub(0x15f8a70,None,[v,v,v],set_visibility)
n.stub(0xced910,v,[v],lambda _:None)
ini=scratch/'EO_WeatherControl.ini';ini.write_text('[Bindings]\nChangeTimeXbox=Y\nChangeTimeKeyboard=117\n[TimeLock]\nEnabled=1\nHour=18.5\n[Weather]\nMode=Storm\n')
plugin.WeatherTestBinding(str(ini));plugin.WeatherTestConfig(str(ini))
update=c.WINFUNCTYPE(None,v)(v.from_address(image+0x2e14350).value)
panel=n.allocate(0x100)
buttons={i:n.allocate(64) for i in (3,5,11)}
labels={}
attached=n.allocate(8);n.pointer(image+0x34e2ce8,attached)
def getprop(obj,out,key):
 if obj==root_visual:return get_visibility(obj,out,key)
 if key==attached:n.pointer(out,None);return out
 return make_name(out,labels[next(i for i,x in buttons.items() if x==obj)])
def put(panel,i,ref):
 labels[i]=c.wstring_at(v.from_address(v.from_address(ref).value+0x28).value)
n.stub(0x15e0f10,v,[v,v,v],getprop)
n.stub(0xced910,v,[v],lambda _:panel)
n.stub(0xb2aae0,v,[v,c.c_int],lambda _,i:buttons[i] if i in labels else None)
n.stub(0x14a8e60,v,[v],lambda _:None)
n.stub(0xb00010,None,[v,c.c_int,v],put)
n.stub(0xb5f0a0,None,[v,c.c_int],lambda _,i:labels.pop(i))
pad_manager=n.allocate(0xac00);n.pointer(pad_manager,image+0x2e7a2e8);pad=pad_manager+0x10
n.pointer(pad_manager+0xab28,pad);n.pointer(image+0x365d7c8,pad_manager);c.c_ubyte.from_address(pad+4).value=1
state=c.c_ushort.from_address(pad+0xc0)
def tick(bits):
 state.value=bits
 update(page)
flags=c.c_ushort.from_address(page+0x537)
for flags.value in (0,1,256):
 tick(0);assert list(labels)==[3],labels
weather=labels[3]
flags.value=257;labels[3]='Game Party'
tick(128);tick(128);tick(0);tick(32768)
assert labels=={3:'Game Party',11:weather} and not shown,labels
tick(0);tick(128);assert len(shown)==1
n.pointer(page+0x2a0,None)
flags.value=0;labels.pop(3);tick(32768);tick(32768)
assert labels=={3:weather} and len(shown)==1,labels
tick(0);tick(32768);assert len(shown)==2
n.pointer(page+0x2a0,None);tick(0)
for binding,expected in [('View',{5:weather}),('None',{}),('bad',{11:weather})]:
 ini.write_text('[Bindings]\nChangeTimeXboxSecondary='+binding+'\n')
 plugin.WeatherTestBinding(str(ini))
 flags.value=257;labels.clear();labels[3]='Game Party';tick(0)
 assert labels=={3:'Game Party',**expected},labels
print('Party prompt, controller handoff, custom and disabled fallback PASS')
