#include <cmath>
#include <cstdint>
#include <cstring>
#include <cassert>
struct Def{uint64_t id=0x3CF3A8C6822394F8ull;const char* name="SelectAnimItemBasic";};
struct Lua{int top=4;int64_t hash=-1;double v[3]={1,2,3};uint32_t result=0;};
constexpr int LUA_TNUMBER=3;
int lua_gettop(Lua*l){return l->top;}
bool lua_isinteger(Lua*,int i){return i==1;}
int64_t lua_tointeger(Lua*l,int){return l->hash;}
int lua_type(Lua*,int){return 3;}
double lua_tonumber(Lua*l,int i){return l->v[i-2];}
int luaL_error(Lua*,const char*,...){return -1;}
void lua_pushinteger(Lua*l,uint32_t n){l->result=n;}
uint64_t cells[21],answer=0xdeadbeef80000001ull;
int n,calls;
void nativeInit(uint64_t h){assert(h==0x3CF3A8C6822394F8ull);n=0;}
void nativePush64(uint64_t v){assert(n<21);cells[n++]=v;}
void pushVec(float x, float y, float z) {
    uint64_t c0 = 0, c1 = 0;
    memcpy(&c0, &x, 4);
    memcpy(reinterpret_cast<char*>(&c0) + 4, &y, 4);
    memcpy(&c1, &z, 4);
    nativePush64(c0);
    nativePush64(c1);
}
const uint64_t* nativeCall(){
 assert(n==21&&cells[0]==0xffffffff&&cells[1]==0x400000003f800000ull&&cells[2]==0x40400000);
 for(int i=3;i<21;++i)if(i!=17)assert(cells[i]==(i==8?UINT64_MAX:0));
 assert(cells[17]!=0&&cells[17]%16==0);
 auto* list=reinterpret_cast<const uint8_t*>(cells[17]);
 for(int i=0;i<48;i++)assert(!list[i]);
 return ++calls==1?&answer:nullptr;
}
int run(Lua* L,Def* d,int first=1){
    // Basic animation-item selection: no external list, material, or opaque filters.
    if (d->id == 0x3CF3A8C6822394F8ull) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L,first))
            return luaL_error(L,"%s requires set hash and three finite context components",d->name);
        const auto hash=lua_tointeger(L,first);
        bool valid=hash!=0 && hash>=-2147483648LL && hash<=4294967295LL;
        float context[3]{};
        for (int i=0;i<3;++i) {
            if (lua_type(L,first+1+i)!=LUA_TNUMBER)
                return luaL_error(L,"%s requires numeric context components",d->name);
            const double x=lua_tonumber(L,first+1+i);
            if (!std::isfinite(x)||std::abs(x)>100000.0) valid=false;
            context[i]=valid?static_cast<float>(x):0.0f;
        }
        uint32_t item=0;
        if (valid) {
            // 5B552D0 reads capacity +C and 5B552F9 reads count +8.
            // Empty list skips all references; 17DC264 skips material on UINT64_MAX.
            alignas(16) uint8_t emptyList[48]{};
            nativeInit(d->id);
            nativePush64(static_cast<uint32_t>(hash));
            pushVec(context[0],context[1],context[2]); // exact 16B context, fourth word zero
            for (int i=3;i<=7;++i) nativePush64(0);
            nativePush64(~uint64_t{0}); // no material override
            for (int i=9;i<=16;++i) nativePush64(0);
            nativePush64(reinterpret_cast<uint64_t>(emptyList));
            for (int i=18;i<=20;++i) nativePush64(0);
            const uint64_t* result=nativeCall();
            if (result) item=static_cast<uint32_t>(result[0]);
        }
        lua_pushinteger(L,item);
        return 1;
    }

 return -2;
}
int main(){
 Lua l;Def d;
 assert(run(&l,&d)==1&&l.result==0x80000001);
 d.name="N_0x3cf3a8c6822394f8";l.hash=0xffffffff;assert(run(&l,&d)==1&&l.result==0);
 l.hash=0;run(&l,&d);l.hash=0x100000000ll;run(&l,&d);l.hash=-2147483649ll;run(&l,&d);
 l.hash=1;l.v[0]=NAN;run(&l,&d);l.v[0]=-100001;run(&l,&d);l.v[0]=INFINITY;run(&l,&d);
 l.top=20;assert(run(&l,&d)==-1&&calls==2);
}
