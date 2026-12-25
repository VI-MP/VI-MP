#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cassert>
struct Entity { uint64_t a,b; bool valid() const{return a!=0;} };
struct Def { uint64_t id; const char* name; };
struct Lua { int count; double v[6]; bool result; };
constexpr int LUA_TNUMBER=3;
int lua_gettop(Lua*L){return L->count;}
int lua_type(Lua*,int){return 3;}
double lua_tonumber(Lua*L,int i){return L->v[i-1];}
bool lua_isinteger(Lua*L,int i){return trunc(L->v[i-1])==L->v[i-1];}
int64_t lua_tointeger(Lua*L,int i){return (int64_t)L->v[i-1];}
int luaL_error(Lua*,const char*,...){return -1;}
void lua_pushboolean(Lua*L,bool v){L->result=v;}
Entity entityOf(int64_t p){return {(uint64_t)p,7};}
uint64_t args[3],ret=1,isPed=1; int pushes,calls; uint64_t id;
bool permit=true;
bool takes(Entity){return permit;}
struct Env { bool (*pedTakesOrders)(Entity); } g_env{takes};
void nativeInit(uint64_t h){id=h;pushes=0;}
void nativePush64(uint64_t a){assert(pushes<3);args[pushes++]=a;}
uint64_t* nativeCall(){assert(args[0]==8&&args[1]==7);if(id==0xD225B15A307E896Eull){assert(pushes==2);return &isPed;}
 ++calls;assert(id==0xABA16E88DDC31078ull&&pushes==3&&!(args[2]%16));
 uint32_t words[24];memcpy(words,(void*)args[2],96);
 for(int i=0;i<24;i++)assert(words[i]==(i==1?0xfedcba98u:0u));
 return ret==2?nullptr:&ret;}
int dispatch(Lua*L,Def*d,int first){
    // Build 1.0.2.1, hash-only item interaction. Keep the normal item validator enabled.
    if (d->id == 0xABA16E88DDC31078ull && !strcmp(d->name, "StartPedItemInteractionByHash")) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) || !lua_isinteger(L, first + 1) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) <= 0 || lua_tointeger(L, first + 1) > 0xffffffffll)
            return luaL_error(L, "%s requires ped and nonzero 32-bit item hash", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool accepted = false;
        if (ped.valid() && (!g_env.pedTakesOrders || g_env.pedTakesOrders(ped))) {
            nativeInit(0xD225B15A307E896Eull);
            nativePush64(ped.a);
            nativePush64(ped.b);
            const uint64_t* isPed = nativeCall();
            if (isPed && (isPed[0] & 0xff)) {
                alignas(16) uint32_t record[24]{};
                record[1] = static_cast<uint32_t>(lua_tointeger(L, first + 1));
                nativeInit(d->id);
                nativePush64(ped.a);
                nativePush64(ped.b);
                nativePush64(reinterpret_cast<uint64_t>(record));
                const uint64_t* result = nativeCall();
                accepted = result && (result[0] & 0xff) != 0;
            }
        }
        lua_pushboolean(L, accepted);
        return 1;
    }

return 0;}
int main(){
 Def d{0xABA16E88DDC31078ull,"StartPedItemInteractionByHash"};
 Lua l{2,{8,0xfedcba98u},false};
 assert(dispatch(&l,&d,1)==1&&l.result);
 ret=2;assert(dispatch(&l,&d,1)==1&&!l.result);
 ret=0x100;assert(dispatch(&l,&d,1)==1&&!l.result);
 isPed=0;assert(dispatch(&l,&d,1)==1&&!l.result);
 isPed=1;permit=false;assert(dispatch(&l,&d,1)==1&&!l.result);
 permit=true;l.v[0]=0;assert(dispatch(&l,&d,1)==1&&!l.result);l.v[0]=8;
 for(double bad: {0.,-1.,4294967296.,4.5}){l.v[1]=bad;assert(dispatch(&l,&d,1)==-1);}
 l.count=1;assert(dispatch(&l,&d,1)==-1);
 d.name="N_0xaba16e88ddc31078";assert(dispatch(&l,&d,1)==0&&calls==3);
 puts("item checks passed");}
