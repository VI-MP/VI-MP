#include "task_vehicle_boot_input.h"
#include "task_interaction_coord_input.h"
#include <cassert>
struct Entity { uint64_t a,b; bool valid()const{return a!=0;} };
struct lua_State {long long p=1,v=2,s=0xffffffffLL; int count=3,bad=0;bool answer=false;};
struct NativeDef {uint64_t id=0x485347F7F7732E64ull;const char*name="TaskVehicleStorageInteraction";};
int lua_gettop(lua_State*l){return l->count;}
int lua_isinteger(lua_State*l,int i){return i!=l->bad;}
long long lua_tointeger(lua_State*l,int i){return i==1?l->p:i==2?l->v:l->s;}
int luaL_error(lua_State*,const char*,...){return -1;}
void lua_pushboolean(lua_State*l,bool b){l->answer=b;}
Entity entityOf(long long h){return h==1?Entity{10,20}:h==2?Entity{0x1111111111111111ULL,0xeeeeeeeeeeeeeeeeULL}:Entity{};}
bool allow=true;
struct Env{bool (*pedTakesOrders)(Entity);} g_env{[](Entity){return allow;}};
uint64_t cells[3],out=1;int pos=0,calls=0;
void nativeInit(uint64_t id){assert(id==0x485347F7F7732E64ull);pos=0;}
void nativePush64(uint64_t v){assert(pos<3);cells[pos++]=v;}
const uint64_t* nativeCall(){
    assert(pos==3&&cells[0]==10&&cells[1]==20&&cells[2]%16==0);
    auto p=reinterpret_cast<const unsigned char*>(cells[2]);
    for(int i=0;i<96;++i)assert(p[i]==(i==4?3:i>=12&&i<16?255:i>=16&&i<24?17:i>=24&&i<32?238:i==52?2:0));
    ++calls;return &out;
}
int invoke(lua_State*L,NativeDef*d,int first){
// Storage, kind 3, explicit selector. No item, auxiliary flags or caller pointer.
    if (d->id == 0x485347F7F7732E64ull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2))
            return luaL_error(L, "%s requires ped and vehicle handles and a selector", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        const auto selector = lua_tointeger(L, first + 2);
        if (!ped.valid() || !vehicle.valid() || !task_interaction_coord_input::validSelector(selector) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        const uint32_t kind = 3, selected = static_cast<uint32_t>(selector);
        std::memcpy(record.bytes.data() + 4, &kind, sizeof(kind));
        std::memcpy(record.bytes.data() + 12, &selected, sizeof(selected));
        nativeInit(d->id);
        nativePush64(ped.a);
        nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(record.data()));
        const uint64_t* result = nativeCall();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
return 0;}
int main(){NativeDef d;lua_State l;
assert(invoke(&l,&d,1)==1&&l.answer);out=256;assert(invoke(&l,&d,1)==1&&!l.answer);
for(auto i:{0LL,-1LL,0x100000000LL}){l.s=i;assert(invoke(&l,&d,1)==1&&!l.answer);}
l={};l.count=2;assert(invoke(&l,&d,1)==-1);
l={};l.bad=2;assert(invoke(&l,&d,1)==-1);
l={};l.v=99;assert(invoke(&l,&d,1)==1&&!l.answer);
l={};l.p=0;assert(invoke(&l,&d,1)==1&&!l.answer);
l={};allow=false;assert(invoke(&l,&d,1)==1&&!l.answer);assert(calls==2);}
