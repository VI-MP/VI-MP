#include "task_vehicle_boot_input.h"
#include "task_interaction_coord_input.h"
#include <cassert>
struct Entity{uint64_t a,b; bool valid()const{return a!=0;}};
struct lua_State{long long a[8]={1,2,0xffffffffLL,57,0xffffffffLL,0,1,2};int count=8,bad=0;bool answer=false;};
struct NativeDef{uint64_t id=0x26DCE7A7FFB4EFE4ull;const char* name="TaskVehicleTransferInventoryItem";};
int lua_gettop(lua_State*l){return l->count;}
int lua_isinteger(lua_State*l,int i){return l->bad!=i;}
long long lua_tointeger(lua_State*l,int i){return l->a[i-1];}
int luaL_error(lua_State*,const char*,...){return -1;}
void lua_pushboolean(lua_State*l,bool v){l->answer=v;}
Entity entityOf(long long h){return h==1?Entity{10,20}:h==2?Entity{0x1111111111111111ull,0xeeeeeeeeeeeeeeeeull}:Entity{};}
bool allow=true;
struct Env{bool (*pedTakesOrders)(Entity);}g_env{[](Entity){return allow;}};
uint64_t active,cells[6],out=1,isPed=1,isVehicle=1,inv=57;int pos=0,calls=0;
void nativeInit(uint64_t id){active=id;pos=0;}
void nativePush64(uint64_t v){assert(pos<6);cells[pos++]=v;}
const uint64_t* nativeCall(){
    if(active==0xA03313B33C26950Bull){assert(pos==2&&cells[0]==entityOf(2).a&&cells[1]==entityOf(2).b);return &isVehicle;}
    assert(cells[0]==10&&cells[1]==20);
    if(active==0xD225B15A307E896Eull){assert(pos==2);return &isPed;}
    if(active==0x5C09919CEC2DCB5Dull){assert(pos==2);return &inv;}
    assert(active==0x26DCE7A7FFB4EFE4ull&&pos==6&&cells[3]==57);
    for(int i:{2,4,5})assert(cells[i]&&cells[i]%16==0);
    assert(cells[4]!=cells[5]);
    auto p=reinterpret_cast<const unsigned char*>(cells[2]);
    for(int i=0;i<96;++i)assert(p[i]==(i==4?2:i>=12&&i<16?255:i>=16&&i<24?17:i>=24&&i<32?238:i==52?2:0));
    uint32_t expected[4]={UINT32_MAX,0,1,2},zero[4]{};
    assert(!memcmp(reinterpret_cast<void*>(cells[4]),expected,16));
    assert(!memcmp(reinterpret_cast<void*>(cells[5]),zero,16));
    ++calls;return &out;
}
int invoke(lua_State*L,NativeDef*d,int first){
    // The game removes an item BEFORE task dispatch. False does not imply rollback.
    if (d->id == 0x26DCE7A7FFB4EFE4ull) {
        if (lua_gettop(L) != first + 7)
            return luaL_error(L, "%s requires ped, vehicle, selector, inventory ID and four item GUID words", d->name);
        for (int i = 0; i != 8; ++i)
            if (!lua_isinteger(L, first + i))
                return luaL_error(L, "%s requires integer arguments", d->name);
        for (int i=0; i<2; ++i) {
            const auto handle=lua_tointeger(L, first+i);
            if (handle < INT32_MIN || handle > INT32_MAX) return luaL_error(L, "%s handle outside int32", d->name);
        }
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        const auto selector = lua_tointeger(L, first + 2);
        const auto inventory = lua_tointeger(L, first + 3);
        alignas(16) uint32_t item[4]{};
        alignas(16) uint32_t absent[4]{};
        for (int i = 0; i != 4; ++i) {
            const auto word = lua_tointeger(L, first + 4 + i);
            if (word < 0 || word > UINT32_MAX)
                return luaL_error(L, "%s requires unsigned 32-bit GUID words", d->name);
            item[i] = static_cast<uint32_t>(word);
        }
        const auto query = [](uint64_t id, Entity entity) -> uint32_t {
            nativeInit(id);
            nativePush64(entity.a);
            nativePush64(entity.b);
            const uint64_t* result = nativeCall();
            return result ? static_cast<uint32_t>(*result) : 0;
        };
        if (!ped.valid() || !vehicle.valid() || !task_interaction_coord_input::validSelector(selector) ||
            inventory <= 0 || inventory > INT32_MAX || !(item[0] | item[1]) || !(item[2] | item[3]) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped)) ||
            !(query(0xD225B15A307E896Eull, ped) & 0xff) ||
            !(query(0xA03313B33C26950Bull, vehicle) & 0xff) ||
            query(0x5C09919CEC2DCB5Dull, ped) != static_cast<uint32_t>(inventory)) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        const uint32_t kind = 2, selected = static_cast<uint32_t>(selector);
        std::memcpy(record.bytes.data() + 4, &kind, sizeof(kind));
        std::memcpy(record.bytes.data() + 12, &selected, sizeof(selected));
        nativeInit(d->id);
        nativePush64(ped.a);
        nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(record.data()));
        nativePush64(static_cast<uint32_t>(inventory));
        nativePush64(reinterpret_cast<uint64_t>(item));
        nativePush64(reinterpret_cast<uint64_t>(absent));
        const uint64_t* result = nativeCall();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

return 0;}
int main(){
    NativeDef d;lua_State l;
    assert(invoke(&l,&d,1)==1&&l.answer);out=256;assert(invoke(&l,&d,1)==1&&!l.answer);
    auto denied=[&](){assert(invoke(&l,&d,1)==1&&!l.answer&&calls==2);l={};};
    for(int i:{0,1,2,3,4}){l.a[i]=0;denied();}
    l.a[6]=l.a[7]=0;denied();l.a[2]=0x100000000LL;denied();l.a[3]=0x80000000LL;denied();
    l.count=5;assert(invoke(&l,&d,1)==-1);l={};
    for(int i=1;i<=8;++i){l.bad=i;assert(invoke(&l,&d,1)==-1);l={};}
    for(int i=4;i<8;++i)for(auto w:{-1LL,0x100000000LL}){l.a[i]=w;assert(invoke(&l,&d,1)==-1);l={};}
    isPed=0;denied();isPed=1;isVehicle=0;denied();isVehicle=1;inv=58;denied();inv=0;denied();inv=57;
    allow=false;denied();
}
