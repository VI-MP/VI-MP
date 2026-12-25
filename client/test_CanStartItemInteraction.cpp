#include <cassert>
#include <cstdint>
struct Entity{uint64_t a,b;bool valid()const{return a!=0;}};
Entity entityOf(int h){return {h==1?1ull:0ull,0x123456789abcdef0ull};}
struct NativeDef{uint64_t id=0x09D93418D2E643B2ull;const char* name="CanStartItemInteraction";};
struct Lua{int top=2;int64_t ped=1,key=0xffffffff;bool answer=false,integer=true;};
int lua_gettop(Lua*l){return l->top;}
bool lua_isinteger(Lua*l,int){return l->integer;}
int64_t lua_tointeger(Lua*l,int i){return i==l->top?l->key:l->ped;}
void lua_pushboolean(Lua*l,bool b){l->answer=b;}
int luaL_error(Lua*,const char*,...){return -1;}
uint64_t cells[3],id,isPedResult=1,answer=1;
int n,requests;
void nativeInit(uint64_t h){id=h;n=0;}
void nativePush64(uint64_t v){assert(n<3);cells[n++]=v;}
const uint64_t* nativeCall(){
 assert(cells[0]==1&&cells[1]==0x123456789abcdef0ull);
 if(id==0xD225B15A307E896Eull){assert(n==2);return &isPedResult;}
 assert(id==0x09D93418D2E643B2ull&&n==3&&cells[2]%16==0);
 auto p=reinterpret_cast<uint32_t*>(cells[2]);
 assert(p[0]==0xffffffffu);
 for(int i=1;i<20;i++)assert(p[i]==0);
 p[1]=53;++requests;return &answer;
}
int run(Lua* L,NativeDef* d,int first=1){
    // Restrict to key lookup with +0x0C and every optional setting zero.
    if (d->id == 0x09D93418D2E643B2ull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first+1) || lua_tointeger(L, first) < INT32_MIN ||
            lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires a ped handle and an interaction key", d->name);
        const auto key = lua_tointeger(L, first+1);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (key <= 0 || key > 0xffffffffll || !ped.valid()) {
            lua_pushboolean(L, false);
            return 1;
        }
        nativeInit(0xD225B15A307E896Eull);
        nativePush64(ped.a); nativePush64(ped.b);
        const uint64_t* isPed = nativeCall();
        if (!isPed || !(isPed[0] & 0xff)) {
            lua_pushboolean(L, false);
            return 1;
        }
        // 44F7E60 reads through +0x42 and writes the resolution at +4.
        // 80 bytes cover the accessed span rounded up to 16-byte alignment.
        alignas(16) uint32_t lookup[20]{};
        lookup[0] = static_cast<uint32_t>(key);
        nativeInit(d->id);
        nativePush64(ped.a); nativePush64(ped.b);
        nativePush64(reinterpret_cast<uint64_t>(lookup));
        const uint64_t* result = nativeCall();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
 return -2;
}
int main(){
 Lua l;NativeDef d;assert(run(&l,&d)==1&&l.answer);
 l.top=3;answer=0x100;assert(run(&l,&d,2)==1&&!l.answer);
 l.top=2;isPedResult=0;run(&l,&d);isPedResult=1;
 l.key=0;run(&l,&d);l.key=-1;run(&l,&d);l.key=0x100000000ll;run(&l,&d);
 l.key=1;l.ped=0;run(&l,&d);l.ped=0x100000001ll;assert(run(&l,&d)==-1);
 l.integer=false;assert(run(&l,&d)==-1&&requests==2);
}
