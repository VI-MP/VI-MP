#include "lead_settings.h"
#include "lead-converse-update-record.h"
#include <cassert>
struct Entity{uint64_t a,b;bool valid()const{return a||b;}};
struct NativeDef{uint64_t id=0xC16F576B054990ACull;const char* name="TaskLeadPedOnWaypointRecording";};
struct lua_State{long long h[3]={1,2,0xffffffffLL};double f[5]={50,5,-1,-1,3};int count=9,bad=0;bool option=true;};
constexpr int LUA_TNUMBER=3,LUA_TBOOLEAN=1;
int lua_gettop(lua_State*l){return l->count;}
int lua_type(lua_State*l,int i){return i==l->bad?0:i==9?LUA_TBOOLEAN:LUA_TNUMBER;}
int lua_isinteger(lua_State*l,int i){return i<=3&&i!=l->bad;}
long long lua_tointeger(lua_State*l,int i){return l->h[i-1];}
double lua_tonumber(lua_State*l,int i){return l->f[i-4];}
int lua_toboolean(lua_State*l,int i){assert(i==9);return l->option;}
int luaL_error(lua_State*,const char*,...){return -1;}
Entity entityOf(long long h){return h==1?Entity{10,20}:h==2?Entity{30,40}:Entity{};}
bool allow=true;
struct Env{bool (*pedTakesOrders)(Entity);}g_env{[](Entity e){assert(e.a==10);return allow;}};
uint64_t id,cells[23],a=1,b=1,mockLoaded=1;
int pos=0,calls=0;bool nullLoaded=false;
void nativeInit(uint64_t v){id=v;pos=0;}
void nativePush64(uint64_t v){assert(pos<23);cells[pos++]=v;}
const uint64_t* nativeCall(){
    if(id==0xD225B15A307E896Eull){assert(pos==2&&cells[1]==cells[0]+10);return cells[0]==10?&a:&b;}
    if(id==0x5FF9C3A234B17417ull){assert(pos==1&&cells[0]==UINT32_MAX);return nullLoaded?nullptr:&mockLoaded;}
    assert(id==0xC16F576B054990ACull&&pos==23);
    for(int i=0;i<4;++i)assert(cells[i]==uint64_t(i+1)*10);
    for(int i=4;i<20;++i)assert(cells[i]==(i==4?0x200000000ull:i==8?0xffffffffull:i==18?0x471c4000ull:0));
    assert(cells[20]==0x40a0000042480000ull&&cells[21]==0xbf800000bf800000ull);
    assert(cells[22]==(calls==0?0x140400000ull:0x40400000ull));++calls;return nullptr;
}
int invoke(lua_State*L,NativeDef*d,int first){
    // Both aliases use a loaded recording, five explicit float settings and one option byte.
    if (d->id == 0xC16F576B054990ACull) {
        if (lua_gettop(L) != first + 8 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 8) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, target ped, recording hash, five numbers and bool", d->name);
        std::array<double,5> fields{};
        for (int i = 0; i < 5; ++i) {
            if (lua_type(L, first + 3 + i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires five numeric settings", d->name);
            fields[i] = lua_tonumber(L, first + 3 + i);
        }
        task_lead_settings::Settings settings{};
        if (!settings.prepare(fields, lua_toboolean(L, first + 8) != 0))
            return luaL_error(L, "%s requires finite float settings", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity other = entityOf(lua_tointeger(L, first + 1));
        const auto hash = lua_tointeger(L, first + 2);
        if (!ped.valid() || !other.valid() || (ped.a == other.a && ped.b == other.b) ||
            hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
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
        for (const auto cell : task_lead_update::route(static_cast<uint32_t>(hash))) nativePush64(cell);
        for (const auto cell : settings.cells) nativePush64(cell);
        (void)nativeCall();
        return 0;
    }

return -2;}
int main(){
    NativeDef d;lua_State l;
    assert(invoke(&l,&d,1)==0&&calls==1);
    d.name="N_0xc16f576b054990ac";l.option=false;assert(invoke(&l,&d,1)==0&&calls==2);
    auto reject=[&](int status=0){assert(invoke(&l,&d,1)==status&&calls==2);l={};};
    for(int i=1;i<=9;++i){l.bad=i;reject(-1);}
    for(int n:{8,10,20,23}){l.count=n;reject(-1);}
    for(int i=0;i<5;++i)for(double v:{1e99,-1e99,double(NAN),double(INFINITY)}){l.f[i]=v;reject(-1);}
    for(int i:{0,1}){l.h[i]=0x100000001LL;reject(-1);l.h[i]=0;reject();}
    l.h[1]=1;reject();for(auto h:{0LL,-1LL,0x100000000LL}){l.h[2]=h;reject();}
    allow=false;reject();allow=true;a=0;reject();a=1;b=0;reject();b=1;
    mockLoaded=0;reject();mockLoaded=256;reject();mockLoaded=1;nullLoaded=true;reject();
}
