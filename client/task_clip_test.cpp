#include <cassert>
#include <cstdint>
struct NativeDef{uint64_t id;const char* name;};
struct lua_State{int n=1; long long key=-1;bool integer=true;double out[7]{};int written=0;};
int lua_gettop(lua_State* L){return L->n;}
bool lua_isinteger(lua_State* L,int){return L->integer;}
long long lua_tointeger(lua_State* L,int){return L->key;}
int luaL_error(lua_State*,const char*,...){return -1;}
void lua_pushboolean(lua_State* L,bool b){L->out[L->written++]=b;}
void lua_pushinteger(lua_State* L,uint32_t i){L->out[L->written++]=i;}
void lua_pushnumber(lua_State* L,double f){L->out[L->written++]=f;}
uint64_t cells[7];int count,calls;uint64_t mockResult=0x101;
void nativeInit(uint64_t k){assert(k==0xA811ABDA63DACBFCull);count=0;}
void nativePush64(uint64_t c){assert(count<7);cells[count++]=c;}
const uint64_t* nativeCall(){
 ++calls;assert(count==7&&cells[0]==UINT32_MAX);
 for(int i=1;i<7;i++){
  assert(cells[i]&&cells[i]%8==0);
  for(int j=1;j<i;j++)assert(cells[i]!=cells[j]);
 }
 *reinterpret_cast<uint32_t*>(cells[1])=UINT32_MAX;
 *reinterpret_cast<uint32_t*>(cells[2])=0x80000001u;
 *reinterpret_cast<float*>(cells[3])=.125f;
 *reinterpret_cast<float*>(cells[4])=-1;
 *reinterpret_cast<float*>(cells[5])=2.5f;
 *reinterpret_cast<uint32_t*>(cells[6])=255;
 return mockResult?&mockResult:nullptr;
}
int invoke(lua_State* L,NativeDef* d,int first=1){
    // All six cells following the item key are separate output addresses.
    if (d->id == 0xA811ABDA63DACBFCull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one animation item hash", d->name);
        const auto key = lua_tointeger(L, first);
        alignas(8) uint32_t dictionary = 0;
        alignas(8) uint32_t clip = 0;
        alignas(8) float phase = 0;
        alignas(8) float value36 = 0;
        alignas(8) float rate = 0;
        alignas(8) uint32_t flags = 0;
        bool ok = false;
        if (key != 0 && key >= -2147483648LL && key <= 4294967295LL) {
            nativeInit(d->id);
            nativePush64(static_cast<uint32_t>(key));
            nativePush64(reinterpret_cast<uint64_t>(&dictionary));
            nativePush64(reinterpret_cast<uint64_t>(&clip));
            nativePush64(reinterpret_cast<uint64_t>(&phase));
            nativePush64(reinterpret_cast<uint64_t>(&value36));
            nativePush64(reinterpret_cast<uint64_t>(&rate));
            nativePush64(reinterpret_cast<uint64_t>(&flags));
            const uint64_t* result = nativeCall();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? dictionary : 0);
        lua_pushinteger(L, ok ? clip : 0);
        lua_pushnumber(L, ok ? phase : 0);
        lua_pushnumber(L, ok ? value36 : 0);
        lua_pushnumber(L, ok ? rate : 0);
        lua_pushinteger(L, ok ? flags : 0);
        return 7;
    }
return 99;}
int main(){
 NativeDef d{0xA811ABDA63DACBFCull,"GetAnimItemClipData"};
 lua_State l{};
 for(int i=0;i<2;i++){
  l.written=0;
  assert(invoke(&l,&d)==7&&l.written==7&&l.out[0]==1);
  assert(l.out[1]==UINT32_MAX&&l.out[2]==0x80000001u&&l.out[3]==.125&&l.out[4]==-1&&l.out[5]==2.5&&l.out[6]==255);
  d.name="N_0xa811abda63dacbfc";l.key=UINT32_MAX;
 }
 for(int i=0;i<2;i++){
  l.written=0;mockResult=i?0x100:0;
  assert(invoke(&l,&d)==7);for(double v:l.out)assert(v==0);
 }
 const long long keys[]={0,-2147483649LL,4294967296LL}; for(long long key:keys){
  l.written=0;l.key=key;assert(invoke(&l,&d)==7);for(double v:l.out)assert(v==0);
 }
 l.n=6;assert(invoke(&l,&d)==-1);l.n=1;l.integer=false;assert(invoke(&l,&d)==-1);
 assert(calls==4);
}
