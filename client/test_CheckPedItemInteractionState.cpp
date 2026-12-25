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
uint64_t args[3],ret=1; int pushes,calls;
uint32_t words[5];
void nativeInit(uint64_t h){assert(h==0xFE7761FB8EF77B8Cull);pushes=0;}
void nativePush64(uint64_t a){assert(pushes<3);args[pushes++]=a;}
uint64_t* nativeCall(){++calls;assert(pushes==3&&args[0]==8&&args[1]==7&&!(args[2]%16));memcpy(words,(void*)args[2],20);return ret==2?nullptr:&ret;}
int dispatch(Lua*L,Def*d,int first){
    // Build 1.0.2.1: synchronous read of four packed floats and a flag word.
    if (d->id == 0xFE7761FB8EF77B8Cull && !strcmp(d->name, "CheckPedItemInteractionState")) {
        const int count = lua_gettop(L) - first + 1;
        if ((count != 1 && count != 6) || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires ped or ped, phaseMin, phaseMax, clipMin, clipMax, flags", d->name);
        struct Criteria { float bounds[4]; uint32_t flags; };
        static_assert(sizeof(Criteria) == 20);
        alignas(16) Criteria criteria{{}, 4};
        if (count == 6) {
            for (int j = 0; j < 4; ++j) {
                const int idx = first + 1 + j;
                const double value = lua_tonumber(L, idx);
                if (lua_type(L, idx) != LUA_TNUMBER || !std::isfinite(value) ||
                    value < 0 || value > 3.4028234663852886e38)
                    return luaL_error(L, "%s requires finite nonnegative float bounds", d->name);
                criteria.bounds[j] = static_cast<float>(value);
                if (value > 0 && criteria.bounds[j] == 0)
                    return luaL_error(L, "%s bound underflows float", d->name);
            }
            const auto flags = lua_tointeger(L, first + 5);
            if (!lua_isinteger(L, first + 5) || (static_cast<uint64_t>(flags) & ~0x3Eull))
                return luaL_error(L, "%s accepts only flag bits 2, 4, 8, 16, 32", d->name);
            criteria.flags = static_cast<uint32_t>(flags);
        }
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool matched = false;
        if (ped.valid()) {
            nativeInit(d->id);
            nativePush64(ped.a);
            nativePush64(ped.b);
            nativePush64(reinterpret_cast<uint64_t>(&criteria));
            const uint64_t* result = nativeCall();
            matched = result && (result[0] & 0xff) != 0;
        }
        lua_pushboolean(L, matched);
        return 1;
    }

return 0;}
int main(){
 Def d{0xFE7761FB8EF77B8Cull,"CheckPedItemInteractionState"};
 Lua l{1,{8},false};
 assert(dispatch(&l,&d,1)==1&&l.result&&words[4]==4&&!(words[0]|words[1]|words[2]|words[3]));
 l=Lua{6,{8,1,2,3,4,62},false};
 assert(dispatch(&l,&d,1)==1&&l.result&&words[0]==0x3f800000&&words[1]==0x40000000&&words[2]==0x40400000&&words[3]==0x40800000&&words[4]==62);
 ret=2;assert(dispatch(&l,&d,1)==1&&!l.result);
 ret=0x100;assert(dispatch(&l,&d,1)==1&&!l.result);
 for(double bad: {1.,64.,-1.,4294967296.,4.5}){l.v[5]=bad;assert(dispatch(&l,&d,1)==-1);}
 l.v[5]=4;
 for(double bad: {double(NAN),double(INFINITY),-1.,1e-90,1e70}){l.v[2]=bad;assert(dispatch(&l,&d,1)==-1);}
 l.count=1;l.v[0]=0;assert(dispatch(&l,&d,1)==1&&!l.result);
 l.count=2;assert(dispatch(&l,&d,1)==-1);
 d.name="N_0xfe7761fb8ef77b8c";assert(dispatch(&l,&d,1)==0&&calls==4);
 puts("host checks passed");
}
