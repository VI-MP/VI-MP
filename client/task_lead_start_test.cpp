#include "lead-converse-update-record.h"
#include <cassert>
struct Entity{uint64_t a,b;bool valid()const{return a!=0;}};
struct NativeDef{uint64_t id=0xCC398F7355E68EE2ull;const char* name="TaskLeadAndConverse";};
struct Lua{int top=4;int64_t ped=1,other=2,hash=0xffffffff;bool option=true;};
int lua_gettop(Lua* l){return l->top;}
int lua_isinteger(Lua*,int i){return i<4;}
int64_t lua_tointeger(Lua* l,int i){return i==1?l->ped:i==2?l->other:l->hash;}
constexpr int LUA_TBOOLEAN=1;
int lua_type(Lua*,int){return 1;}
int lua_toboolean(Lua* l,int){return l->option;}
int luaL_error(Lua*,const char*,...){return -1;}
Entity entityOf(int p){return {static_cast<uint64_t>(p),42};}
bool allowed=true;
bool auth(Entity){return allowed;}
struct Env{bool (*pedTakesOrders)(Entity);}g_env{auth};
uint64_t id,words[26],pedResult=1,loadedResult=1;
int count,requests;
void nativeInit(uint64_t h){id=h;count=0;}
void nativePush64(uint64_t v){assert(count<26);words[count++]=v;}
const uint64_t* nativeCall(){
 if(id==0xD225B15A307E896Eull){assert(count==2);return &pedResult;}
 if(id==0x5FF9C3A234B17417ull){assert(count==1&&words[0]==0xffffffff);return &loadedResult;}
 assert(id==0xCC398F7355E68EE2ull&&count==26);++requests;return nullptr;
}
int run(Lua* L,NativeDef* d,int first=1){
    // Named lead-and-converse creation: exact 26 cells, recorded waypoint
    // route only, both ped handles, five engine-default distance settings.
    if (d->id == 0xCC398F7355E68EE2ull) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 3) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, other ped, recording hash, bool", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity other = entityOf(lua_tointeger(L, first + 1));
        const auto hash = lua_tointeger(L, first + 2);
        if (!ped.valid() || !other.valid() || (ped.a==other.a && ped.b==other.b) ||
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
        for (const auto cell : task_lead_update::startFrame(ped.a,ped.b,other.a,other.b,
                static_cast<uint32_t>(hash),lua_toboolean(L, first + 3))) nativePush64(cell);
        (void)nativeCall();
        return 0;
    }
 return -2;
}
int main(){
 Lua l;NativeDef d;
 assert(run(&l,&d)==0&&requests==1);
 assert(words[0]==1&&words[1]==42&&words[2]==2&&words[3]==42&&words[20]==1);
 for(int i=0;i<16;++i)assert(words[4+i]==(i==0?0x200000000ull:i==4?0xffffffffull:i==14?0x471c4000ull:0ull));
 for(int i=21;i<26;++i)assert(words[i]==0xbf800000u);
 d.name="N_0xcc398f7355e68ee2";l.option=false;run(&l,&d);assert(words[20]==0&&requests==2);
 l.hash=0;run(&l,&d);l.hash=0x100000000ll;run(&l,&d);l.hash=0xffffffff;
 l.other=1;run(&l,&d);l.other=0;run(&l,&d);l.other=0x100000002ll;assert(run(&l,&d)==-1);l.other=2;
 l.ped=0;run(&l,&d);l.ped=1;allowed=false;run(&l,&d);allowed=true;
 pedResult=0x100;run(&l,&d);pedResult=1;loadedResult=0x100;run(&l,&d);
 l.top=24;assert(run(&l,&d)==-1&&requests==2);
}
