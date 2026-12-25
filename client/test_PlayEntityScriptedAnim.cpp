#include "anim_record.h"
#include <cmath>
#include <cassert>
struct Entity {uint64_t a,b;bool valid() const{return a!=0;}};
Entity entityOf(int p){return {static_cast<uint64_t>(p),0xaabbccdd00000000ull+static_cast<uint64_t>(p)};}
bool allowed=true, recordingLoaded=true, option=true;uint64_t wrong=0;
bool orders(Entity e){assert(e.a==42);return allowed;}
struct Env{bool (*pedTakesOrders)(Entity);}g_env{orders};
struct NativeDef{uint64_t id;const char* name;};
struct lua_State{int count=10; double a[10]={42,43,4294967295.,50,5,-1,-1,3,1,0.5};int boolean=9;};
constexpr int LUA_TNUMBER=3,LUA_TBOOLEAN=1;
int lua_gettop(lua_State* l){return l->count;}
int lua_type(lua_State* l,int i){return i==l->boolean?1:3;}
double lua_tonumber(lua_State* l,int i){return l->a[i-1];}
int lua_toboolean(lua_State* l,int i){return l->a[i-1]!=0;}
bool lua_isinteger(lua_State* l,int i){double d=lua_tonumber(l,i);return lua_type(l,i)==3&&d==std::floor(d);}
long long lua_tointeger(lua_State* l,int i){return static_cast<long long>(lua_tonumber(l,i));}
int luaL_error(lua_State*,const char*,...){return -1;}
uint64_t cells[24];int count,calls,checks;uint64_t id;
void nativeInit(uint64_t k){id=k;count=0;}
void nativePush64(uint64_t c){assert(count<24);cells[count++]=c;}
const uint64_t* nativeCall(){
 static const uint64_t yes=0x101,no=0x100;
 if(id==0xD225B15A307E896Eull){assert(count==2);++checks;return cells[0]==wrong?&no:&yes;}

 if(id==0xFF64BF35D8009017ull){assert(count==1&&cells[0]==UINT32_MAX);return recordingLoaded?&yes:&no;}
 assert(id==0xB818030E885E113Aull&&count==3&&cells[2]%16==0);
 ++calls;
 assert(cells[0]==42&&cells[1]==entityOf(42).b);
 const auto& r=*reinterpret_cast<const task_animation::Record*>(cells[2]);
 assert(r.words[2]==UINT32_MAX&&r.words[3]==0x87654321);
 return nullptr;
}
int invoke(lua_State* L,NativeDef* d,int first=1){
    // Restricted ped animation, no caller pointer, flags or optional transforms.
    if (d->id == 0xB818030E885E113Aull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2))
            return luaL_error(L, "%s requires a ped and dictionary and clip hashes", d->name);
        const auto dictionary = lua_tointeger(L, first + 1);
        const auto clip = lua_tointeger(L, first + 2);
        if (dictionary <= 0 || dictionary > 0xffffffffll || clip <= 0 || clip > 0xffffffffll)
            return luaL_error(L, "%s requires nonzero 32-bit hashes", d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        nativeInit(0xD225B15A307E896Eull);
        nativePush64(ped.a); nativePush64(ped.b);
        const uint64_t* isPed = nativeCall();
        if (!isPed || !(isPed[0] & 0xff)) return 0;
        nativeInit(0xFF64BF35D8009017ull);
        nativePush64(static_cast<uint32_t>(dictionary));
        const uint64_t* loaded = nativeCall();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        task_animation::Record data(static_cast<uint32_t>(dictionary), static_cast<uint32_t>(clip));
        nativeInit(d->id);
        nativePush64(ped.a); nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(&data));
        (void)nativeCall();
        return 0;
    }

return 99;}
int main(){
 NativeDef a{0xB818030E885E113Aull,"PlayEntityScriptedAnim"};
 lua_State l{3,{42,4294967295.,0x87654321}};
 assert(invoke(&l,&a)==0&&calls==1&&checks==1);
 l.count=2;assert(invoke(&l,&a)==-1);l.count=3;
 l.a[2]=4294967296.;assert(invoke(&l,&a)==-1);
 l.a[2]=0;assert(invoke(&l,&a)==-1);l.a[2]=0x87654321;
 l.a[1]=-1;assert(invoke(&l,&a)==-1);l.a[1]=4294967295.;
 allowed=false;assert(invoke(&l,&a)==0);allowed=true;
 wrong=42;assert(invoke(&l,&a)==0);wrong=0;
 recordingLoaded=false;assert(invoke(&l,&a)==0);assert(calls==1);
}
