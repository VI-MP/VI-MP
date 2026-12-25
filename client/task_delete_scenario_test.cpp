#include <cstdint>
#include <cassert>
struct Entity { uint64_t a,b; bool valid() const {return a!=0;} };
struct NativeDef { uint64_t id=0xB0A5FD7C7E6B7201ull; const char* name="DeleteScenarioPoint"; } def;
struct lua_State { int top=1; int64_t handle=42; bool nil=false,integer=true; };
int lua_gettop(lua_State* L){return L->top;}
bool lua_isnil(lua_State* L,int){return L->nil;}
bool lua_isinteger(lua_State* L,int){return L->integer;}
int64_t lua_tointeger(lua_State* L,int i){assert(i==L->top);return L->handle;}
int luaL_error(lua_State*,const char*,...){return -1;}
const NativeDef* upNative(lua_State*){return &def;}
Entity entityOf(int h){return {h==42?0x123456789abcdef0ull:0ull,0xffffffffffffffffull};}
uint64_t id,cells[2],exists=1;
int count,deletions;
bool missing=false;
void nativeInit(uint64_t hash){id=hash;count=0;}
void nativePush64(uint64_t v){assert(count<2);cells[count++]=v;}
const uint64_t* nativeCall(){
 auto p=entityOf(42);
 if(id==0x69186B2E7BEB8A53ull){
  assert(count==2&&cells[0]==p.a&&cells[1]==p.b);
  return missing?nullptr:&exists;
 }
 assert(id==def.id&&count==1&&cells[0]%16==0);
 auto* ref=reinterpret_cast<Entity*>(cells[0]);
 assert(ref->a==p.a&&ref->b==p.b);++deletions;return nullptr;
}
int callTyped(lua_State* L,const NativeDef* d,int first){
    // Scenario deletion consumes a pointer to a 16-byte scenario reference.
    // Route named, managed and InvokeNative calls through the same owned copy.
    if (d->id == 0xB0A5FD7C7E6B7201ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires a scenario point handle", d->name);
        alignas(16) Entity ref = entityOf(lua_tointeger(L, first));
        static_assert(sizeof(Entity) == 16);
        if (!ref.valid()) return 0;
        nativeInit(0x69186B2E7BEB8A53ull); // DoesScenarioPointExist: same engine validity check.
        nativePush64(ref.a); nativePush64(ref.b);
        const uint64_t* exists = nativeCall();
        if (!exists || !(exists[0] & 0xff)) return 0;
        nativeInit(d->id);
        nativePush64(reinterpret_cast<uint64_t>(&ref));
        (void)nativeCall();
        return 0;
    }
 return -2;
}
int l_delete_scenario_point(lua_State* L) {
    if (lua_gettop(L)==0 || lua_isnil(L,1)) return 0; // preserve named no-op
    return callTyped(L, upNative(L), 1);
}
int main(){
 lua_State l;
 assert(l_delete_scenario_point(&l)==0&&deletions==1);
 l.top=2;assert(callTyped(&l,&def,2)==0&&deletions==2);
 assert(l_delete_scenario_point(&l)==-1);
 l.top=0;assert(l_delete_scenario_point(&l)==0);
 l.top=1;l.nil=true;assert(l_delete_scenario_point(&l)==0);l.nil=false;
 l.integer=false;assert(l_delete_scenario_point(&l)==-1);l.integer=true;
 l.handle=0x10000002all;assert(l_delete_scenario_point(&l)==-1);
 l.handle=0;l_delete_scenario_point(&l);
 l.handle=42;exists=0x100;l_delete_scenario_point(&l);
 missing=true;exists=1;l_delete_scenario_point(&l);
 assert(deletions==2);
}
