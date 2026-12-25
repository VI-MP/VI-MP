#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cassert>
#include "scenario_search.h"
struct Def{uint64_t id=0xD0C86B82471DEC2Full;const char* name="GetScenarioPointCountInBox";};
struct Lua{int top=6;double v[6]={1,2,3,4,5,6};int result;};
constexpr int LUA_TNUMBER=3;
int lua_gettop(Lua*l){return l->top;}
int lua_type(Lua*,int){return 3;}
double lua_tonumber(Lua*l,int i){return l->v[i-1];}
int luaL_error(Lua*,const char*,...){return -2;}
void lua_pushinteger(Lua*l,int n){l->result=n;}
uint64_t id,cells[7],created=77;
int n,creates,queries,deletes,mode;
void nativeInit(uint64_t h){id=h;n=0;}
void nativePush64(uint64_t v){assert(n<7);cells[n++]=v;}
void pushVec(float x, float y, float z) {
    uint64_t c0 = 0, c1 = 0;
    memcpy(&c0, &x, 4);
    memcpy(reinterpret_cast<char*>(&c0) + 4, &y, 4);
    memcpy(&c1, &z, 4);
    nativePush64(c0);
    nativePush64(c1);
}
const uint64_t* nativeCall(){
 if(id==0xE5062379AFDFDD05ull){
  ++creates;assert(n==7&&cells[0]==0x9fde1ac6);
  assert(cells[1]==0x400000003f800000ull&&cells[2]==0x40400000);
  assert(!cells[3]&&!cells[4]&&cells[5]==0x40a0000040800000ull&&cells[6]==0x40c00000);
  return &created;
 }
 assert(cells[0]==77);
 if(id==0xA3B9C5ACBC079810ull){assert(n==1);++deletes;return nullptr;}
 ++queries;assert(id==0xD0C86B82471DEC2Full&&n==7);
 for(int i=2;i<7;++i)assert(!cells[i]);
 auto** slot=reinterpret_cast<scenario_search::Scratch**>(cells[1]);
 auto& s=**slot;assert(s.capacity==4096&&s.length==0&&s.mode==1);
 if(mode==1)s.length=4096;
 if(mode==2)s.guard=0;
 if(mode==3)*slot=nullptr;
 if(mode==4)s.length=4097;
 return mode==5?nullptr:&created;
}
int run(Lua* L,Def* d,int first=1){
    // Count scenario points inside a temporary, axis-aligned box. Never trust a caller volume ID.
    if (d->id == 0xD0C86B82471DEC2Full) {
        if (lua_gettop(L) != first + 5)
            return luaL_error(L, "%s requires center x,y,z and positive scale x,y,z", d->name);
        float v[6]{};
        bool valid = true;
        for (int i=0; i<6; ++i) {
            if (lua_type(L, first+i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires six numeric coordinates and scales", d->name);
            const double x = lua_tonumber(L, first+i);
            if (!std::isfinite(x) || (i<3 ? std::abs(x)>100000.0 : x<0.01 || x>1000.0)) valid = false;
            v[i] = valid ? static_cast<float>(x) : 0.0f;
        }
        int count = -1;
        if (valid) {
            using Scratch = scenario_search::Scratch;
            std::unique_ptr<Scratch> scratch(new (std::nothrow) Scratch);
            if (scratch) {
                nativeInit(0xE5062379AFDFDD05ull); // CreateVolumeByHash: exact volbox shape.
                nativePush64(0x9FDE1AC6u);
                pushVec(v[0],v[1],v[2]); pushVec(0,0,0); pushVec(v[3],v[4],v[5]);
                const uint64_t* result = nativeCall();
                const uint32_t volume = result ? static_cast<uint32_t>(result[0]) : 0xffffffffu;
                if (volume != 0 && volume != 0xffffffffu) {
                    Scratch* slot = scratch.get();
                    nativeInit(d->id);
                    nativePush64(volume); nativePush64(reinterpret_cast<uint64_t>(&slot));
                    for (int i=0;i<5;++i) nativePush64(0); // no type filter, extra checks or sorting
                    const bool invoked = nativeCall() != nullptr;
                    if (invoked) count = scratch->checked(slot);
                    nativeInit(0xA3B9C5ACBC079810ull); // Delete only the just-created volume.
                    nativePush64(volume);
                    (void)nativeCall();
                }
            }
        }
        lua_pushinteger(L,count);
        return 1;
    }

 return -3;
}
int main(){
 Lua l;Def d;
 for(mode=0;mode<6;++mode){assert(run(&l,&d)==1);assert(l.result==(mode==0?0:mode==1?4096:-1));}
 created=0xffffffff;run(&l,&d);assert(l.result==-1);
 created=0;run(&l,&d);
 l.v[3]=0;run(&l,&d);l.v[3]=1001;run(&l,&d);l.v[3]=NAN;run(&l,&d);
 l.top=7;assert(run(&l,&d)==-2);
 assert(creates==8&&queries==6&&deletes==6);
}
