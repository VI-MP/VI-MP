#include <cassert>
#include <cstdint>
struct NativeDef {uint64_t id=0x80376182069907CDull;const char* name="GetAnimItemMotionClip";};
struct Lua{int top=1;int64_t key=-1;uint64_t out[3]{};int n=0;};
int lua_gettop(Lua*l){return l->top;}
int lua_isinteger(Lua*,int){return 1;}
int luaL_error(Lua*,const char*,...){return -1;}
int64_t lua_tointeger(Lua*l,int){return l->key;}
void lua_pushinteger(Lua*l,uint64_t v){l->out[l->n++]=v;}
void lua_pushboolean(Lua*l,bool v){l->out[l->n++]=v;}
uint64_t cells[3],result=1;int count,calls;
void nativeInit(uint64_t id){assert(id==0x80376182069907CDull);count=0;}
void nativePush64(uint64_t v){assert(count<3);cells[count++]=v;}
const uint64_t* nativeCall(){
 ++calls;assert(count==3&&cells[0]==0xffffffff&&cells[1]!=cells[2]);
 assert(cells[1]%8==0&&cells[2]%8==0);
 *reinterpret_cast<uint32_t*>(cells[1])=0xffffffff;
 *reinterpret_cast<uint32_t*>(cells[2])=0x80000000;
 return &result;
}
int run(Lua* L,NativeDef* d,int first=1){
 L->n=0;
    // Animation-item motion clip lookup: two DWORD output hashes, not external pointers.
    if (d->id == 0x80376182069907CDull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one animation item hash", d->name);
        const auto key = lua_tointeger(L, first);
        alignas(8) uint32_t dictionary = 0;
        alignas(8) uint32_t clip = 0;
        bool ok = false;
        if (key != 0 && key >= -2147483648LL && key <= 4294967295LL) {
            nativeInit(d->id);
            nativePush64(static_cast<uint32_t>(key));
            nativePush64(reinterpret_cast<uint64_t>(&dictionary));
            nativePush64(reinterpret_cast<uint64_t>(&clip));
            const uint64_t* result = nativeCall();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? dictionary : 0);
        lua_pushinteger(L, ok ? clip : 0);
        return 3;
    }

 return -2;
}
int main(){
 Lua l; NativeDef d;
 assert(run(&l,&d)==3&&l.out[0]==1&&l.out[1]==0xffffffff&&l.out[2]==0x80000000);
 d.name="N_0x80376182069907cd";l.key=0xffffffff;result=0x100;
 assert(run(&l,&d)==3&&l.out[0]==0&&l.out[1]==0&&l.out[2]==0);
 l.key=0;run(&l,&d);l.key=0x100000000ll;run(&l,&d);l.key=-2147483649ll;run(&l,&d);
 l.top=3;assert(run(&l,&d)==-1&&calls==2);
}
