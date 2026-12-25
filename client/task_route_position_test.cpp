#include <cassert>
#include <cstdint>
#include <cmath>
struct NativeDef {uint64_t id=0x996762451A138FFAull;const char* name="GetPositionAlongRoute";};
struct Lua{int top=2;int64_t hash=0xffffffff;double distance=2,out[7]{};int n=0;};
int lua_gettop(Lua*l){return l->top;}
int lua_isinteger(Lua*,int){return 1;}
int lua_type(Lua*,int){return 3;}
constexpr int LUA_TNUMBER=3;
int luaL_error(Lua*,const char*,...){return -1;}
int64_t lua_tointeger(Lua*l,int){return l->hash;}
double lua_tonumber(Lua*l,int){return l->distance;}
void lua_pushnumber(Lua*l,double v){l->out[l->n++]=v;}
void lua_pushboolean(Lua*l,bool v){l->out[l->n++]=v;}
uint64_t cells[4],response=1;int count,calls;
void nativeInit(uint64_t id){assert(id==0x996762451A138FFAull);count=0;}
void nativePush64(uint64_t v){assert(count<4);cells[count++]=v;}
void pushF(float f){assert(f==2);nativePush64(0x40000000);}
const uint64_t* nativeCall(){
 ++calls;assert(count==4&&cells[0]==0xffffffff&&cells[2]!=cells[3]);
 for(int i=2;i<4;++i){
  assert(cells[i]%16==0);auto* p=reinterpret_cast<float*>(cells[i]);
  for(int j=0;j<4;++j)p[j]=float((i-2)*3+j+1);
 }
 return &response;
}
int run(Lua* L,NativeDef* d,int first=1){
 L->n=0;
    // Recorded route sampling writes two aligned 16-byte vectors. The fourth
    // native argument is an auxiliary output vector, not a scalar/foreign address.
    if (d->id == 0x996762451A138FFAull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            lua_type(L, first + 1) != LUA_TNUMBER)
            return luaL_error(L, "%s requires recording hash and distance", d->name);
        const auto hash = lua_tointeger(L, first);
        const double requested = lua_tonumber(L, first + 1);
        alignas(16) float position[4]{};
        alignas(16) float auxiliary[4]{};
        bool ok = false;
        if (hash > 0 && static_cast<uint64_t>(hash) <= 0xffffffffull &&
            requested >= 0.0 && requested <= 3.4028234663852886e38) {
            const auto distance = static_cast<float>(requested);
            nativeInit(d->id);
            nativePush64(static_cast<uint32_t>(hash)); pushF(distance);
            nativePush64(reinterpret_cast<uint64_t>(position));
            nativePush64(reinterpret_cast<uint64_t>(auxiliary));
            const uint64_t* result = nativeCall();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        for (int i=0;i<3;++i) lua_pushnumber(L, ok ? position[i] : 0.0f);
        for (int i=0;i<3;++i) lua_pushnumber(L, ok ? auxiliary[i] : 0.0f);
        return 7;
    }
 return -2;
}
int main(){
 Lua l; NativeDef d;
 assert(run(&l,&d)==7&&l.n==7&&l.out[0]==1);
 for(int i=1;i<=6;++i)assert(l.out[i]==i);
 response=0x100;run(&l,&d);for(double x:l.out)assert(x==0);
 l.distance=-1;run(&l,&d);l.distance=1e300;run(&l,&d);
 l.distance=NAN;run(&l,&d);l.distance=2;l.hash=0;run(&l,&d);
 l.hash=0x100000000ll;run(&l,&d);l.top=4;assert(run(&l,&d)==-1&&calls==2);
}
