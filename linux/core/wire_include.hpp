// Upstream client/wire.h defines wire::tdiff with external linkage. Make it inline so the
// unchanged header can be included from more than one core translation unit.
#pragma once
#define tdiff inline tdiff
#include "wire.h"
#undef tdiff
