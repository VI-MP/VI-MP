#include <cassert>
#include <initializer_list>
#include <cstdint>
#include <cstring>
#include <cstdio>
struct NativeDef { const char* name; uint64_t id; char ret; const char* args; };
bool givesOrder(const NativeDef* d) {
    return d->ret == '-' && d->args[0] == 'e' &&
           (d->id == 0x805795B80008F164ull || !strncmp(d->name, "Task", 4) || !strcmp(d->name, "DriveVehicleToPointFast") ||
            !strcmp(d->name, "PutPedDirectlyIntoCoverFromTarget") || !strcmp(d->name, "ClearPedTaskTarget") ||
            !strcmp(d->name, "ClearPedTaskAimTarget") ||
            !strncmp(d->name, "FleePed", 7) || !strncmp(d->name, "FleeCoord", 9) ||
             !strncmp(d->name, "ClearPedTasks", 13) || !strcmp(d->name, "StopAnimTask"));
}
int main(){
 for(const char* name:{"StartPedScenarioAtPoint","RequestPedScenarioSearch","N_0x805795b80008f164"}){
    NativeDef d{name,0x805795B80008F164ull,'-', "ei"};
    assert(givesOrder(&d));
    d.id=1; assert(!givesOrder(&d));
 }
 NativeDef task{"TaskSomething",1,'-', "ei"};assert(givesOrder(&task));
 NativeDef query{"IsPedBusy",1,'b', "e"};assert(!givesOrder(&query));
 puts("producer guard passed");
}
