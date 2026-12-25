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
#include "scenario_search.h"
#include <cstdlib>
#include <algorithm>
bool failAllocation=false;
int allocations=0;
void* operator new(size_t n,const std::nothrow_t&) noexcept {
    if (failAllocation)return nullptr;
    ++allocations;
    return std::malloc(n);
}
void operator delete(void* ptr) noexcept {if(ptr)--allocations;std::free(ptr);}
void operator delete(void* ptr,size_t) noexcept {if(ptr)--allocations;std::free(ptr);}
void lua_pushinteger(Lua* L,int value) {assert(allocations==0);L->result=value;}
uint64_t args[7],word;
int pushes,calls,candidates,fault;
bool filter=false;
void nativeInit(uint64_t h){assert(h==0x654F5B4D56EE660Cull);pushes=0;}
void nativePush64(uint64_t a){assert(pushes<7);args[pushes++]=a;}
uint64_t* nativeCall(){
 ++calls;
 assert(pushes==7&&args[0]==0xdeadbeefu&&args[1]&&!(args[1]%8));
 for(int i=2;i<7;++i)assert(args[i]==0);
 auto** slot=reinterpret_cast<scenario_search::Scratch**>(args[1]);
 auto* obj=*slot;
 assert(allocations==1&&obj&&!(uintptr_t(obj)%16)&&obj->length==0&&obj->capacity==4096&&obj->mode==1);
 const int hits=std::min(candidates,4096);
 for(int i=0;i<hits;++i){
    if(filter && i%3==2)continue;
    assert(obj->length<obj->capacity&&obj->mode==1);
    obj->words[obj->length++]=0xfefefefefefefefeull;
    *slot=obj;
 }
 assert(obj->guard==scenario_search::guardWord);
 switch(fault){
 case 1:return nullptr;
 case 2:*slot=nullptr;break;
 case 3:obj->length=4097;break;
 case 4:obj->guard=0;break;
 case 5:obj->capacity++;break;
 case 6:obj->mode=0;break;
 case 7:obj->descriptor=1;break;
 case 8:obj->stride=16;break;
 case 9:obj->padding=1;break;
 case 10:obj->reserved=1;break;
 case 11:*slot=reinterpret_cast<scenario_search::Scratch*>(uintptr_t(16));break;
 }
 return &word;
}
int dispatch(Lua*L,Def*d,int first){
    // Script area registry key, default type selector and all options disabled.
    if (d->id == 0x654F5B4D56EE660Cull && !strcmp(d->name, "GetScriptAreaScenarioPointCount")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first) == 0)
            return luaL_error(L, "%s requires a nonzero script area ID", d->name);
        const auto key = static_cast<uint32_t>(lua_tointeger(L, first));
        const int count = scenario_search::count([&](scenario_search::Scratch** slot) {
            nativeInit(d->id);
            nativePush64(key);
            nativePush64(reinterpret_cast<uint64_t>(slot));
            for (int j = 0; j < 5; ++j) nativePush64(0);
            return nativeCall() != nullptr;
        });
        lua_pushinteger(L, count);
        return 1;
    }

return 0;}
int main(){
 Def d{0x654F5B4D56EE660Cull,"GetScriptAreaScenarioPointCount"};
 Lua l{1,{-559038737},-1};
 for(bool b:{true,false})for(int n:{0,1,2,3,255,256,257,4095,4096,4097,8192}){
    filter=b;candidates=n;
    int v=std::min(n,4096);if(b)v-=v/3;
    assert(dispatch(&l,&d,1)==1&&l.result==v);
 }
 for(fault=1;fault<=11;++fault)assert(dispatch(&l,&d,1)==1&&l.result==-1);
 const int before=calls;
 failAllocation=true;assert(dispatch(&l,&d,1)==1&&l.result==-1);failAllocation=false;
 for(double bad:{0.,0.5,2147483648.,-2147483649.}){l.v[0]=bad;assert(dispatch(&l,&d,1)==-1);}
 l.count=2;assert(dispatch(&l,&d,1)==-1);
 d.name="N_0x654f5b4d56ee660c";assert(dispatch(&l,&d,1)==0&&calls==before&&allocations==0);
 puts("area count host checks passed");
}
