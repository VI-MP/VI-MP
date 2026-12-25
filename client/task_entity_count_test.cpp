#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cassert>
struct Entity { uint64_t a,b; bool valid() const{return a!=0;} };
struct Def { uint64_t id; const char* name; };
struct Lua { int count; double v[6]; int result; };
constexpr int LUA_TNUMBER=3;
int lua_gettop(Lua*L){return L->count;}
int lua_type(Lua*,int){return 3;}
double lua_tonumber(Lua*L,int i){return L->v[i-1];}
bool lua_isinteger(Lua*L,int i){return trunc(L->v[i-1])==L->v[i-1];}
int64_t lua_tointeger(Lua*L,int i){return (int64_t)L->v[i-1];}
int luaL_error(Lua*,const char*,...){return -1;}
void lua_pushboolean(Lua*L,bool v){L->result=v;}
Entity entityOf(int64_t p){return {(uint64_t)p,7};}
#include "scenario_count.h"
void lua_pushinteger(Lua* L,int value) { L->result=value; }
uint64_t args[3],statusWord;
int pushes,calls,candidates,fault;
void nativeInit(uint64_t h){assert(h==0x100615D94FDC6AEDull);pushes=0;}
void nativePush64(uint64_t a){assert(pushes<3);args[pushes++]=a;}
uint64_t* nativeCall(){
 ++calls;assert(pushes==3&&args[0]==8&&args[1]==7&&!(args[2]%8));
 auto** slot=reinterpret_cast<scenario_count::Scratch**>(args[2]);
 auto* obj=*slot;
 assert(obj&&!(uintptr_t(obj)%16)&&obj->length==128&&obj->capacity==256&&obj->mode==1);
 const unsigned stop=obj->length;
 statusWord=0;
 for(int i=0;i<candidates;++i){
    if(i%3==2)continue; // invalid reference is skipped
    assert(obj->length<obj->capacity&&obj->mode==1);
    obj->words[obj->length++]=0xfefefefefefefefeull;
    *slot=obj;
    if(++statusWord>=stop)break;
 }
 for(unsigned i=0;i<128;++i)assert(obj->words[i]==0);
 assert(obj->guard==scenario_count::canary);
 switch(fault){
 case 1:return nullptr;
 case 2:*slot=nullptr;break;
 case 3:obj->length=127;break;
 case 4:obj->length=257;break;
 case 5:obj->length--;break;
 case 6:statusWord=129;break;
 case 7:statusWord=UINT64_MAX;break;
 case 8:obj->guard=0;break;
 case 9:obj->capacity++;break;
 case 10:obj->mode=0;break;
 case 11:obj->descriptor=1;break;
 case 12:obj->stride=16;break;
 case 13:statusWord+=0x100000000ull;break;
 case 14:obj->padding=1;break;
 case 15:obj->reserved=1;break;
 case 16:*slot=reinterpret_cast<scenario_count::Scratch*>(uintptr_t(16));break;
 }
 return &statusWord;
}
int dispatch(Lua*L,Def*d,int first){
    // Entity query only. The raw alias keeps its existing dispatch.
    if (d->id == 0x100615D94FDC6AEDull && !strcmp(d->name, "GetEntityScenarioPointCountUpTo128")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires one entity handle", d->name);
        const Entity entity = entityOf(lua_tointeger(L, first));
        int count = -1;
        if (entity.valid()) {
            scenario_count::Scratch scratch;
            auto* slot = &scratch;
            nativeInit(d->id);
            nativePush64(entity.a);
            nativePush64(entity.b);
            nativePush64(reinterpret_cast<uint64_t>(&slot));
            const uint64_t* result = nativeCall();
            count = scratch.checked(slot, result);
        }
        lua_pushinteger(L, count);
        return 1;
    }

return 0;}
int main(){
 Def d{0x100615D94FDC6AEDull,"GetEntityScenarioPointCountUpTo128"};
 Lua l{1,{8},-1};
 for(int n:{0,1,2,3,189,190,191,192,193,194,4096}){
    candidates=n;
    int v=n-n/3; if(v>128)v=128;
    assert(dispatch(&l,&d,1)==1&&l.result==v);
 }
 for(fault=1;fault<=16;++fault)assert(dispatch(&l,&d,1)==1&&l.result==-1);
 const int before=calls;
 l.v[0]=0;assert(dispatch(&l,&d,1)==1&&l.result==-1);
 for(double bad:{0.5,4294967304.,-4294967296.}){l.v[0]=bad;assert(dispatch(&l,&d,1)==-1);}
 l.count=2;assert(dispatch(&l,&d,1)==-1);
 d.name="N_0x100615d94fdc6aed";assert(dispatch(&l,&d,1)==0&&calls==before);
 puts("entity count host checks passed");
}
