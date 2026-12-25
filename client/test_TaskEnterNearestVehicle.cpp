#include <cstdint>
#include <cassert>
struct Entity{uint64_t a,b;bool valid()const{return a||b;}};
struct NativeDef{uint64_t id=0x9FB305D8317CB29Full;const char* name="TaskEnterNearestVehicle";};
struct lua_State{long long h=1;int n=1;bool integer=true,answer=false;};
int lua_gettop(lua_State*l){return l->n;}
int lua_isinteger(lua_State*l,int){return l->integer;}
long long lua_tointeger(lua_State*l,int){return l->h;}
void lua_pushboolean(lua_State*l,bool v){l->answer=v;}
int luaL_error(lua_State*,const char*,...){return -1;}
Entity entityOf(long long h){return h==1?Entity{11,22}:Entity{};}
bool allow=true;
struct Env{bool (*pedTakesOrders)(Entity);}g_env{[](Entity e){assert(e.a==11);return allow;}};
uint64_t id,cells[2],validPed=1,out=1;int pos=0,calls=0;bool missing=false;
void nativeInit(uint64_t v){id=v;pos=0;}
void nativePush64(uint64_t v){assert(pos<2);cells[pos++]=v;}
const uint64_t* nativeCall(){
    if(id==0xD225B15A307E896Eull){assert(pos==2&&cells[0]==11&&cells[1]==22);return &validPed;}
    assert(id==0x9FB305D8317CB29Full&&pos==1&&cells[0]&&cells[0]%16==0);
    auto r=reinterpret_cast<const uint64_t*>(cells[0]);assert(r[0]==11&&r[1]==22&&!r[2]&&!r[3]);
    ++calls;return missing?nullptr:&out;
}
int invoke(lua_State*L,NativeDef*d,int first){
    // The optional vehicle is absent so the engine searches near the ped.
    if (d->id == 0x9FB305D8317CB29Full) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires one ped handle", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        nativeInit(0xD225B15A307E896Eull);
        nativePush64(ped.a);
        nativePush64(ped.b);
        const auto* isPed = nativeCall();
        if (!isPed || !(isPed[0] & 0xff)) {
            lua_pushboolean(L, false);
            return 1;
        }
        alignas(16) uint64_t refs[4]{ped.a, ped.b, 0, 0};
        nativeInit(d->id);
        nativePush64(reinterpret_cast<uint64_t>(refs));
        const auto* result = nativeCall();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

return -2;}
int main(){
  lua_State l;NativeDef d;
  assert(invoke(&l,&d,1)==1&&l.answer);d.name="N_0x9fb305d8317cb29f";
  out=256;assert(invoke(&l,&d,1)==1&&!l.answer);missing=true;assert(invoke(&l,&d,1)==1&&!l.answer&&calls==3);
  auto deny=[&](int status=1){assert(invoke(&l,&d,1)==status&&!l.answer&&calls==3);l={};};
  l.h=0;deny();l.h=0x100000001LL;deny(-1);l.integer=false;deny(-1);l.n=2;deny(-1);
  allow=false;deny();allow=true;validPed=256;deny();
}
