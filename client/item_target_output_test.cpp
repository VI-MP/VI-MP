#include "item_target_output.h"
#include <cassert>
#include <cstdint>
#include <cstring>
int main() {
    item_target_output::Output o;
    assert(reinterpret_cast<uintptr_t>(o.data()) % 16 == 0);
    assert(o.guardIntact());
    item_target_output::Fields f;
    uint64_t ea = 0xABCDEF01ull, eb = 0x76543210ull;
    uint32_t w16 = 0xFEDCBA98u, w20 = 0x89ABCDEFu;
    float a[3] = {1.f, 2.f, -3.f}, b[3] = {4.f, -5.f, 6.f};
    std::memcpy(o.bytes.data(), &ea, 8); std::memcpy(o.bytes.data()+8, &eb, 8);
    std::memcpy(o.bytes.data()+16, &w16, 4); std::memcpy(o.bytes.data()+20, &w20, 4);
    std::memcpy(o.bytes.data()+32, a, 12); std::memcpy(o.bytes.data()+48, b, 12);
    assert(o.decode(true, f) && f.entityA == ea && f.entityB == eb && f.word16 == w16 && f.word20 == w20);
    assert(f.vector32[2] == -3.f && f.vector48[1] == -5.f);
    assert(!o.decode(false, f) && f.entityA == 0 && f.word16 == 0 && f.vector32[0] == 0);
    o.bytes[64] = 0;
    assert(!o.guardIntact() && !o.decode(true, f) && f.entityB == 0 && f.word20 == 0);
    return 0;
}
