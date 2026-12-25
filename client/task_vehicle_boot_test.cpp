#include "task_vehicle_boot_input.h"
#include <cassert>
int main() {
    task_vehicle_boot_input::Record r(0x1122334455667788ull,0xffeeddccbbaa9988ull);
    const unsigned char expected[] = {136,119,102,85,68,51,34,17,136,153,170,187,204,221,238,255};
    for (int i=0;i<96;++i)
        assert(r.bytes[i]==(i>=16 && i<32 ? expected[i-16] : i==52 ? 2 : 0));
}

static_assert(!task_vehicle_boot_input::entryModeValid(0) && task_vehicle_boot_input::entryModeValid(1) && task_vehicle_boot_input::entryModeValid(2) && !task_vehicle_boot_input::entryModeValid(3) && !task_vehicle_boot_input::entryModeValid(0x100000001LL));
