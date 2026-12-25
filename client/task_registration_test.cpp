#include <cassert>
#include <cstdint>
struct Entity{uint64_t a,b;bool valid()const{return a!=0;}};
Entity entityOf(int h){return {static_cast<uint64_t>(h),0xffff000000000000ull+static_cast<uint64_t>(h)};}
struct NativeDef{uint64_t id=0x36EB3900A8A0EB2Full;const char* name="RegisterScenarioPointObjectTarget";};
struct Lua{int top=4;int64_t v[3]={1,2,-1};bool answer=false;};
int lua_gettop(Lua*l){return l->top;}
bool lua_isinteger(Lua*,int i){return i<4;}
int64_t lua_tointeger(Lua*l,int i){return l->v[i-1];}
int lua_toboolean(Lua*,int){return 1;}
constexpr int LUA_TBOOLEAN=1;
int lua_type(Lua*,int){return 1;}
void lua_pushboolean(Lua*l,bool b){l->answer=b;}
int luaL_error(Lua*,const char*,...){return -1;}
uint64_t cells[6],id,pointResult=1,objectResult=1,answer=1;
int n,requests;
void nativeInit(uint64_t h){id=h;n=0;}
void nativePush64(uint64_t v){assert(n<6);cells[n++]=v;}
const uint64_t* nativeCall(){
 if(id==0x69186B2E7BEB8A53ull){assert(n==2&&cells[0]==1&&cells[1]==entityOf(1).b);return &pointResult;}
 if(id==0x5C8A0210F5D85AB9ull){assert(n==2&&cells[0]==2&&cells[1]==entityOf(2).b);return &objectResult;}
 assert(id==0x36EB3900A8A0EB2Full&&n==6&&cells[4]==0xffffffff&&cells[5]==1);
 assert(cells[0]==1&&cells[1]==entityOf(1).b&&cells[2]==2&&cells[3]==entityOf(2).b);
 ++requests;return &answer;
}
int run(Lua* L,NativeDef* d,int first=1){
    // Register an association between a mapped scenario point and an object.
    // The key is a 32-bit opaque comparison key; no raw addresses accepted.
    if (d->id == 0x36EB3900A8A0EB2Full) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 3) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires scenario point, object, 32-bit key and bool", d->name);
        const Entity point = entityOf(lua_tointeger(L, first));
        const Entity object = entityOf(lua_tointeger(L, first + 1));
        const auto key = lua_tointeger(L, first + 2);
        bool ok = false;
        if (point.valid() && object.valid() && key >= -2147483648LL && key <= 4294967295LL) {
            nativeInit(0x69186B2E7BEB8A53ull);
            nativePush64(point.a); nativePush64(point.b);
            const uint64_t* exists = nativeCall();
            if (exists && (exists[0] & 0xff)) {
                nativeInit(0x5C8A0210F5D85AB9ull);
                nativePush64(object.a); nativePush64(object.b);
                const uint64_t* type = nativeCall();
                if (type && (type[0] & 0xff)) {
                    nativeInit(d->id);
                    nativePush64(point.a); nativePush64(point.b);
                    nativePush64(object.a); nativePush64(object.b);
                    nativePush64(static_cast<uint32_t>(key));
                    nativePush64(lua_toboolean(L, first + 3) ? 1 : 0);
                    const uint64_t* result = nativeCall();
                    ok = result && (result[0] & 0xff);
                }
            }
        }
        lua_pushboolean(L, ok);
        return 1;
    }

 return -2;
}
int main(){
 Lua l;NativeDef d;
 assert(run(&l,&d)==1&&l.answer);
 d.name="N_0x36eb3900a8a0eb2f";l.v[2]=0xffffffff;answer=0x100;run(&l,&d);assert(!l.answer);
 pointResult=0;run(&l,&d);pointResult=1;objectResult=0;run(&l,&d);objectResult=1;
 l.v[2]=0x100000000ll;run(&l,&d);l.v[2]=-2147483649ll;run(&l,&d);
 l.v[1]=0x100000002ll;assert(run(&l,&d)==-1);
 l.top=5;assert(run(&l,&d)==-1&&requests==2);
}
