#include <cstdint>
#include <initializer_list>
#include <cmath>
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


 assert(count==3&&cells[2]%16==0);
 ++calls;
 assert(cells[0]==42&&cells[1]==entityOf(42).b);
 auto r=reinterpret_cast<const uint32_t*>(cells[2]);
 for(int i=0;i<12;++i)assert(r[i]==(i==2?1u:i==4?4u:i==10?UINT32_MAX:0u));
 return nullptr;
}
int invoke(lua_State* L,NativeDef* d,int first=1){
    // These four TASK handlers append one DWORD per array element to distinct task 221 lists.
    // Neither the numeric alias nor the named form accepts an address or caller-supplied count.
    if (d->id == 0x7615D0A185F4B2ACull || d->id == 0xAE525813EE9C9927ull ||
        d->id == 0x6BE8C71E50E68923ull || d->id == 0xEDAA64445FAD9F75ull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            !lua_isinteger(L, first + 1))
            return luaL_error(L, "%s requires a ped and one integer tag ID", d->name);
        const auto tag = lua_tointeger(L, first + 1);
        if (tag <= 0 || static_cast<uint64_t>(tag) > 0xffffffffull)
            return luaL_error(L, "%s requires a nonzero 32-bit tag ID", d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        nativeInit(0xD225B15A307E896Eull);
        nativePush64(ped.a); nativePush64(ped.b);
        const uint64_t* isPed = nativeCall();
        if (!isPed || !(isPed[0] & 0xff)) return 0;
        alignas(16) uint32_t record[12]{};
        record[2] = 1; // +0x08 count
        record[4] = sizeof(uint32_t); // +0x10 stride
        record[10] = static_cast<uint32_t>(tag); // +0x28 first element
        nativeInit(d->id);
        nativePush64(ped.a); nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(record));
        (void)nativeCall();
        return 0;
    }

return 99;}
int main(){
 for(auto hash : {0x7615D0A185F4B2ACull,0xAE525813EE9C9927ull,0x6BE8C71E50E68923ull,0xEDAA64445FAD9F75ull}){
  NativeDef a{hash,"named"};
  lua_State l{2,{42,4294967295.}};
  calls=0;checks=0;
  assert(invoke(&l,&a)==0&&calls==1&&checks==1&&id==hash);
  a.name="raw";assert(invoke(&l,&a)==0&&calls==2&&checks==2&&id==hash);
  l.count=3;assert(invoke(&l,&a)==-1);l.count=2;
  l.boolean=2;assert(invoke(&l,&a)==-1);l.boolean=9;
  for(double invalid:{-1.,0.,4294967296.,1.5}){l.a[1]=invalid;assert(invoke(&l,&a)==-1);}
  l.a[1]=4294967295.;
  l.a[0]=0;assert(invoke(&l,&a)==0);l.a[0]=42;
  allowed=false;assert(invoke(&l,&a)==0);allowed=true;
  wrong=42;assert(invoke(&l,&a)==0);wrong=0;assert(calls==2);
 }
}
