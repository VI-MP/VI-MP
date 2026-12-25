#include "vehicle_waypoint.h"
#include <cassert>
struct Entity{uint64_t a,b;bool valid()const{return a||b;}};
struct NativeDef{uint64_t id;const char* name;};
constexpr int LUA_TNUMBER=3,LUA_TBOOLEAN=1;
struct lua_State{
    int offset=2,bad=-1,count=18;
    double value[18]{4294967295.,2,8,12,16,20,1,0,2.5,1.5,-44,3.5,52,4.5,5.5,92,6.5,1};
    long long vehicles[2]{1,2};
};
int lua_gettop(lua_State*l){return l->count;}
int lua_type(lua_State*l,int i){int k=i-l->offset-1;return i==l->bad?0:k==6||k==7||k==17?LUA_TBOOLEAN:LUA_TNUMBER;}
int lua_isinteger(lua_State*l,int i){return lua_type(l,i)==LUA_TNUMBER;}
long long lua_tointeger(lua_State*l,int i){return i<=l->offset?l->vehicles[1+i-l->offset]:static_cast<long long>(l->value[i-l->offset-1]);}
double lua_tonumber(lua_State*l,int i){return l->value[i-l->offset-1];}
int lua_toboolean(lua_State*l,int i){return lua_tonumber(l,i)!=0.;}
int luaL_error(lua_State*,const char*,...){return -1;}
Entity entityOf(long long h){return h==1?Entity{10,20}:h==2?Entity{30,40}:Entity{};}
bool allow=true;
struct Env{bool (*pedTakesOrders)(Entity);}g_env{[](Entity e){assert(e.a==10);return allow;}};
uint64_t active,cells[23],isPed=1,isVehicle=1,seatValue[2]{10,20},seatFree=1,loadedValue=1,countResult=1;
int pos=0,calls=0,pointCount=9;
void nativeInit(uint64_t v){active=v;pos=0;}
void nativePush64(uint64_t v){assert(pos<23);cells[pos++]=v;}
const uint64_t* nativeCall(){
    if(active==0xD225B15A307E896Eull){assert(pos==2&&cells[0]==10&&cells[1]==20);return &isPed;}
    if(active==0xA03313B33C26950Bull){assert(pos==2&&cells[0]==30&&cells[1]==40);return &isVehicle;}
    if(active==0x8F49AC9944BF22DDull||active==0x355B131B1FAD3E4Eull){
        assert(pos==3&&cells[0]==30&&cells[1]==40&&cells[2]==UINT32_MAX);
        return active==0x8F49AC9944BF22DDull?seatValue:&seatFree;
    }
    if(active==0x5FF9C3A234B17417ull){assert(pos==1&&cells[0]==UINT32_MAX);return &loadedValue;}
    if(active==0xFE5F8DCBACBCACD3ull){assert(pos==2&&cells[0]==UINT32_MAX&&cells[1]%16==0);
        *reinterpret_cast<int32_t*>(cells[1])=pointCount;return &countResult;}
    if(active==0x34E64E76400AF82Eull){
        const uint64_t expected[]={10,20,30,40,0x2ffffffffull,0xc00000008ull,0x1400000010ull,
            0x4020000000000001ull,0xbf800000ull,0xffffffd43fc00000ull,0x3440600000ull,
            0,0,0,0x4090000000000000ull,0x5c40b00000ull};
        assert(pos==16&&!memcmp(cells,expected,sizeof expected));
    }else{
        assert(active==0x1DDE51CFFBE2E856ull);
        const uint64_t expected[]={30,40,UINT32_MAX,16,2,12,8,0x40200000u,1,0x40d00000u,0,20,0x3fc00000u,
            0xffffffd4u,0,0,0,52,0x40600000u,1,0x40900000u,0x40b00000u,92};
        assert(pos==23&&!memcmp(cells,expected,sizeof expected));
    }
    ++calls;return nullptr;
}
int invoke(lua_State*L,NativeDef*d,int first){
    // Vehicle waypoint calls with the inline auxiliary block and flags clear.
    if (d->id == 0x34E64E76400AF82Eull || d->id == 0x1DDE51CFFBE2E856ull) {
        const bool driver = d->id == 0x34E64E76400AF82Eull;
        const int vehicleSlot = first + (driver ? 1 : 0);
        const int count = driver ? 16 : 18;
        if (lua_gettop(L) != vehicleSlot + count)
            return luaL_error(L, "%s requires %d arguments", d->name, vehicleSlot-first+1+count);
        for (int i=first; i<=vehicleSlot; ++i)
            if (!lua_isinteger(L,i) || lua_tointeger(L,i)<INT32_MIN || lua_tointeger(L,i)>INT32_MAX)
                return luaL_error(L, "%s requires entity handles", d->name);
        const Entity vehicle = entityOf(lua_tointeger(L,vehicleSlot));
        const Entity ped = driver ? entityOf(lua_tointeger(L,first)) : Entity{};
        if (!vehicle.valid() || (driver && (!ped.valid() ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))))) return 0;
        vehicle_waypoint::Fields v{};
        constexpr char types[] = "uiiiiibbffififfifb";
        for (int i=0; i<count; ++i) {
            const int slot = vehicleSlot+1+i;
            if (types[i]=='b') {
                if (lua_type(L,slot)!=LUA_TBOOLEAN) return luaL_error(L,"%s expected bool",d->name);
                v[i] = lua_toboolean(L,slot) ? 1 : 0;
            } else if (types[i]=='f') {
                if (lua_type(L,slot)!=LUA_TNUMBER || !vehicle_waypoint::packFloat(lua_tonumber(L,slot),v[i]))
                    return luaL_error(L,"%s expected finite float",d->name);
            } else {
                if (!lua_isinteger(L,slot)) return luaL_error(L,"%s expected integer",d->name);
                const auto n = lua_tointeger(L,slot);
                if (i==0 ? (n<=0 || n>0xffffffffLL) : (n<INT32_MIN || n>INT32_MAX))
                    return luaL_error(L,"%s invalid integer range",d->name);
                v[i] = static_cast<uint32_t>(n);
            }
        }
        if (v[1]>INT32_MAX || v[2]>INT32_MAX || v[2]<v[1]) return 0;
        const auto check = [](uint64_t id, Entity e) {
            nativeInit(id);
            nativePush64(e.a); nativePush64(e.b);
            const auto* result = nativeCall();
            return result && (result[0]&0xff);
        };
        if ((driver && !check(0xD225B15A307E896Eull,ped)) || !check(0xA03313B33C26950Bull,vehicle)) return 0;
        nativeInit(0x8F49AC9944BF22DDull); // GET_PED_IN_VEHICLE_SEAT, driver
        nativePush64(vehicle.a); nativePush64(vehicle.b); nativePush64(UINT32_MAX);
        const auto* seat = nativeCall();
        if (!seat || seat[0] != ped.a || seat[1] != ped.b) return 0;
        if (!driver) {
            nativeInit(0x355B131B1FAD3E4Eull); // IS_VEHICLE_SEAT_FREE
            nativePush64(vehicle.a); nativePush64(vehicle.b); nativePush64(UINT32_MAX);
            const auto* available = nativeCall();
            if (!available || !(available[0]&0xff)) return 0;
        }
        nativeInit(0x5FF9C3A234B17417ull);
        nativePush64(v[0]);
        const auto* loaded = nativeCall();
        if (!loaded || !(loaded[0]&0xff)) return 0;
        alignas(16) int32_t points[4]{};
        nativeInit(0xFE5F8DCBACBCACD3ull); // WAYPOINT_RECORDING_GET_NUM_POINTS
        nativePush64(v[0]);
        nativePush64(reinterpret_cast<uint64_t>(points));
        const auto* counted = nativeCall();
        if (!counted || !(counted[0]&0xff) || points[0]<=0 || v[2]>=static_cast<uint32_t>(points[0])) return 0;
        nativeInit(d->id);
        if (driver) { nativePush64(ped.a); nativePush64(ped.b); }
        nativePush64(vehicle.a); nativePush64(vehicle.b);
        if (driver) {
            for (auto cell : vehicle_waypoint::advanced(v)) nativePush64(cell);
        } else {
            for (auto cell : vehicle_waypoint::noDriver(v)) nativePush64(cell);
        }
        (void)nativeCall();
        return 0;
    }


return -2;}
int main(){
    for(bool driver:{true,false}){
        NativeDef d{driver?0x34E64E76400AF82Eull:0x1DDE51CFFBE2E856ull,driver?"TaskVehicleFollowWaypointRecordingAdvanced":"TaskVehicleFollowWaypointRecordingNoDriver"};
        lua_State initial;if(!driver){initial.offset=1;initial.count=19;seatValue[0]=seatValue[1]=0;}
        lua_State l=initial;
        const int start=calls;
        assert(invoke(&l,&d,1)==0&&calls==start+1);
        d.name=driver?"N_0x34e64e76400af82e":"N_0x1dde51cffbe2e856";
        assert(invoke(&l,&d,1)==0&&calls==start+2);
        auto reject=[&](){invoke(&l,&d,1);assert(calls==start+2);l=initial;};
        for(int i=1;i<=initial.count;i++){l.bad=i;reject();}
        l.count--;reject();l.count++;reject();l.vehicles[1]=0;reject();
        for(double h:{0.,-1.,4294967296.}){l.value[0]=h;reject();}
        for(double v:{double(NAN),double(INFINITY),1e99}){l.value[8]=v;reject();}
        l.value[1]=-1;reject();l.value[2]=1;reject();l.value[2]=9;reject();
        l.value[10]=2147483648.;reject();
        if(driver){allow=false;reject();allow=true;isPed=0;reject();isPed=1;}
        else{seatFree=0;reject();seatFree=1;}
        seatValue[1]++;reject();seatValue[1]--;
        isVehicle=0;reject();isVehicle=1;loadedValue=256;reject();loadedValue=1;
        countResult=0;reject();countResult=1;pointCount=0;reject();pointCount=9;
    }
}
