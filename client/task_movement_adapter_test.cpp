#include "speed_input.h"
#include <cassert>
#include <limits>
struct Entity {uint64_t a,b;bool valid() const{return a!=0;}};
Entity entityOf(int p){return {static_cast<uint64_t>(p),92};}
bool allowed=true;
bool orders(Entity){return allowed;}
struct Env{bool (*pedTakesOrders)(Entity);}g_env{orders};
struct NativeDef{uint64_t id;const char* name;};
struct lua_State{int count; double a[4];};
constexpr int LUA_TNUMBER=3;
int lua_gettop(lua_State* l){return l->count;}
int lua_type(lua_State*,int){return 3;}
double lua_tonumber(lua_State* l,int i){return l->a[i-1];}
bool lua_isinteger(lua_State* l,int i){double d=lua_tonumber(l,i);return d==std::floor(d);}
long long lua_tointeger(lua_State* l,int i){return static_cast<long long>(lua_tonumber(l,i));}
int luaL_error(lua_State*,const char*,...){return -1;}
uint64_t cells[5];int count,calls;uint64_t id;
void nativeInit(uint64_t k){id=k;count=0;}
void nativePush64(uint64_t c){assert(count<5);cells[count++]=c;}
void push32(uint32_t c){nativePush64(c);}
void nativeCall(){
 ++calls; assert(cells[0]==42&&cells[1]==92&&cells[2]%16==0);
 auto& s=*reinterpret_cast<task_speed_input::Record*>(cells[2]);
 assert(s.reserved==0&&s.magnitude==0.5f&&s.type==1&&s.gait==1);
 if(id==0x4ADD532BD741B248ull)assert(count==5&&cells[3]==0xbf800000&&cells[4]==15);
 else assert(count==3);
}
int invoke(lua_State* L,NativeDef* d,int first=1){
// Own the script speed pointer for both hash and named dispatch. Only mode 1/gait 1.
    if (d->id == 0x4ADD532BD741B248ull || d->id == 0x8852786E0E699005ull) {
        const bool wander = d->id == 0x4ADD532BD741B248ull;
        if (lua_gettop(L) != first + (wander ? 3 : 1) || !lua_isinteger(L,first) ||
            lua_tointeger(L,first) < INT32_MIN || lua_tointeger(L,first) > INT32_MAX ||
            lua_type(L,first+1) != LUA_TNUMBER ||
            (wander && (lua_type(L,first+2) != LUA_TNUMBER || !lua_isinteger(L,first+3))))
            return luaL_error(L,"%s expects a ped, speed magnitude and (for wander) scalar and flags",d->name);
        task_speed_input::Record speed{};
        uint32_t optionBits{};
        const auto flags = wander ? lua_tointeger(L,first+3) : 0;
        if (!task_speed_input::prepare(speed,lua_tonumber(L,first+1),
                wander ? lua_tonumber(L,first+2) : 0,flags,optionBits))
            return luaL_error(L,"%s requires speed in [0,1], finite float scalar and flags 0..15",d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L,first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        nativeInit(d->id);
        nativePush64(ped.a);
        nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(&speed));
        if (wander) { push32(optionBits); push32(static_cast<uint32_t>(flags)); }
        (void)nativeCall();
        return 0;
    }
return 99;}
int main(){
 NativeDef a{0x4ADD532BD741B248ull,"wander"},b{0x8852786E0E699005ull,"travel"};
 lua_State l{4,{42,0.5,-1,15}};
 assert(invoke(&l,&a)==0&&calls==1);
 l.a[3]=16;assert(invoke(&l,&a)==-1);l.a[3]=0;
 l.a[2]=1e99;assert(invoke(&l,&a)==-1);
 l.count=2;assert(invoke(&l,&a)==-1);assert(invoke(&l,&b)==0&&calls==2);
 allowed=false;assert(invoke(&l,&b)==0);allowed=true;
 l.a[0]=0;assert(invoke(&l,&b)==0);l.a[0]=42;
 l.a[1]=std::numeric_limits<double>::quiet_NaN();assert(invoke(&l,&b)==-1);
 l.a[1]=1.01;assert(invoke(&l,&b)==-1);l.a[1]=-1;assert(invoke(&l,&b)==-1);
 assert(calls==2);
}
