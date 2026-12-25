#include "lead-converse-update-record.h"
#include "speed_input.h"
#include "lead_settings.h"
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
 if(id==0x5FF9C3A234B17417ull){assert(count==1&&cells[0]==UINT32_MAX);return recordingLoaded?&yes:&no;}
 assert(id==0x593B20376E51EA4Aull&&count==24);
 ++calls;
 assert(cells[0]==42&&cells[1]==entityOf(42).b&&cells[2]==43&&cells[3]==entityOf(43).b);
 for(int i=4;i<20;++i)assert(cells[i]==(i==4?0x200000000ull:i==8?UINT32_MAX:i==18?0x471c4000u:0));
 assert(cells[20]==0x40a0000042480000ull&&cells[21]==0xbf800000bf800000ull);
 assert(cells[22]==(option?0x140400000ull:0x40400000ull));
 assert(cells[23]&&cells[23]%16==0);
 auto& s=*reinterpret_cast<const task_speed_input::Record*>(cells[23]);
 assert(s.reserved==0&&s.magnitude==0.5f&&s.type==1&&s.gait==1);
 return nullptr;
}
int invoke(lua_State* L,NativeDef* d,int first=1){
    // Both spellings use the checked waypoint route and an owned script-speed record.
    if (d->id == 0x593B20376E51EA4Aull) {
        if (lua_gettop(L) != first + 9 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 8) != LUA_TBOOLEAN || lua_type(L, first + 9) != LUA_TNUMBER)
            return luaL_error(L, "%s requires two peds, recording, five settings, bool and magnitude", d->name);
        std::array<double,5> fields{};
        for (int i = 0; i < 5; ++i) {
            if (lua_type(L, first + 3 + i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires numeric settings", d->name);
            fields[i] = lua_tonumber(L, first + 3 + i);
        }
        task_lead_settings::Settings settings{};
        task_speed_input::Record speed{};
        uint32_t ignored{};
        if (!settings.prepare(fields, lua_toboolean(L, first + 8) != 0) ||
            !task_speed_input::prepare(speed, lua_tonumber(L, first + 9), 0, 0, ignored))
            return luaL_error(L, "%s requires finite float settings and magnitude in [0,1]", d->name);
        const auto hash = lua_tointeger(L, first + 2);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        const Entity other = entityOf(static_cast<int>(lua_tointeger(L, first + 1)));
        if (hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
            !ped.valid() || !other.valid() || (ped.a == other.a && ped.b == other.b) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        for (const auto& target : {ped, other}) {
            nativeInit(0xD225B15A307E896Eull);
            nativePush64(target.a); nativePush64(target.b);
            const uint64_t* isPed = nativeCall();
            if (!isPed || !(isPed[0] & 0xff)) return 0;
        }
        nativeInit(0x5FF9C3A234B17417ull);
        nativePush64(static_cast<uint32_t>(hash));
        const uint64_t* loaded = nativeCall();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        nativeInit(d->id);
        nativePush64(ped.a); nativePush64(ped.b);
        nativePush64(other.a); nativePush64(other.b);
        for (auto cell : task_lead_update::route(static_cast<uint32_t>(hash))) nativePush64(cell);
        for (auto cell : settings.cells) nativePush64(cell);
        nativePush64(reinterpret_cast<uint64_t>(&speed));
        (void)nativeCall();
        return 0;
    }

return 99;}
int main(){
 NativeDef a{0x593B20376E51EA4Aull,"TaskLeadPedOnWaypointRecordingWithSpeed"};
 lua_State l{};
 assert(invoke(&l,&a)==0&&calls==1&&checks==2);
 a.name="N_0x593b20376e51ea4a";l.a[8]=0;option=false;
 assert(invoke(&l,&a)==0&&calls==2&&checks==4);
 l.count=21;assert(invoke(&l,&a)==-1);l.count=10;
 l.boolean=0;assert(invoke(&l,&a)==-1);l.boolean=9;
 l.a[9]=1.1;assert(invoke(&l,&a)==-1);l.a[9]=NAN;assert(invoke(&l,&a)==-1);l.a[9]=.5;
 l.a[6]=1e99;assert(invoke(&l,&a)==-1);l.a[6]=-1;
 l.a[2]=4294967296.;assert(invoke(&l,&a)==0);l.a[2]=0;assert(invoke(&l,&a)==0);l.a[2]=4294967295.;
 l.a[1]=42;assert(invoke(&l,&a)==0);l.a[1]=0;assert(invoke(&l,&a)==0);l.a[1]=43;
 allowed=false;assert(invoke(&l,&a)==0);allowed=true;
 wrong=42;assert(invoke(&l,&a)==0);wrong=43;assert(invoke(&l,&a)==0);wrong=0;
 recordingLoaded=false;assert(invoke(&l,&a)==0);assert(calls==2);
}
