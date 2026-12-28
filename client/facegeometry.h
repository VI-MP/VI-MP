#pragma once
#include "faceshape.h"

namespace face {
struct Reference {
    FmHead target;
    std::vector<FitPoint> fit;
};
using ReferenceBank = std::array<Reference, 4>;
const ReferenceBank& references();
}
