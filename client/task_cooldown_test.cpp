#include <cstdint>
#include <cstring>
#include <cassert>
struct NativeDef{uint64_t id=0x2EBDAACF261592AAull;const char* name="MarkAnimItemUsed";};
struct lua_State{long long a[5]{-9,0x12345678LL,0xFFFFFFFFLL,0x98765432LL,0xABCDEF01LL};int n=5,bad=0,answer=-1;};
int lua_gettop(lua_State*l){return l->n;}
int lua_isinteger(lua_State*l,int i){return i!=l->bad;}
long long lua_tointeger(lua_State*l,int i){return l->a[i-1];}
void lua_pushinteger(lua_State*l,int v){l->answer=v;}
int luaL_error(lua_State*,const char*,...){return -1;}
uint64_t cells[3],out=1;int pos=0,calls=0;bool missing=false;
void nativeInit(uint64_t v){assert(v==0x2EBDAACF261592AAull);pos=0;}
void nativePush64(uint64_t v){assert(pos<3);cells[pos++]=v;}
const uint64_t* nativeCall(){
    assert(pos==3&&cells[0]==0xfffffff7ull&&cells[1]==0xffffffff12345678ull&&cells[2]==0xabcdef0198765432ull);
    ++calls;return missing?nullptr:&out;
}
int invoke(lua_State*L,NativeDef*d,int first){
    // Catalogue animation helper. The original vector alias remains unchanged.
    // The engine returns 1 even when the item is absent or ineligible.
    if (d->id == 0x2EBDAACF261592AAull && !strcmp(d->name, "MarkAnimItemUsed")) {
        if (lua_gettop(L) != first + 4 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires an item ID and four unsigned owner words", d->name);
        uint32_t owner[4]{};
        for (int i = 0; i < 4; ++i) {
            const int slot = first + 1 + i;
            if (!lua_isinteger(L, slot) || lua_tointeger(L, slot) < 0 || lua_tointeger(L, slot) > 0xffffffffLL)
                return luaL_error(L, "%s requires four unsigned 32-bit owner words", d->name);
            owner[i] = static_cast<uint32_t>(lua_tointeger(L, slot));
        }
        nativeInit(d->id);
        nativePush64(static_cast<uint32_t>(lua_tointeger(L, first)));
        nativePush64(owner[0] | (uint64_t{owner[1]} << 32));
        nativePush64(owner[2] | (uint64_t{owner[3]} << 32));
        const auto* result = nativeCall();
        lua_pushinteger(L, result ? static_cast<int32_t>(result[0]) : 0);
        return 1;
    }
return -2;}
int main(){
  lua_State l;NativeDef d;assert(invoke(&l,&d,1)==1&&l.answer==1);
  missing=true;assert(invoke(&l,&d,1)==1&&!l.answer&&calls==2);
  auto deny=[&](){assert(invoke(&l,&d,1)==-1&&calls==2);l={};};
  for(int i=1;i<=5;++i){l.bad=i;deny();}
  for(int i=1;i<=4;++i){l.a[i]=-1;deny();l.a[i]=0x100000000LL;deny();}
  l.n=2;deny();l.a[0]=0x80000000LL;deny();l.a[0]=-2147483649LL;deny();
  d.name="N_0x2ebdaacf261592aa";l.n=2;assert(invoke(&l,&d,1)==-2&&calls==2);
}
