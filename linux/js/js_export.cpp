// SPDX-License-Identifier: GPL-3.0-or-later
#include "js_abi.h"

extern "C" __attribute__((visibility("default"))) const VimpJsApi* vimp_js_api() {
    static const VimpJsApi api{kVimpJsAbi, js::init, js::ready, js::version, js::start, js::run, js::stop, js::ref, js::tick};
    return &api;
}
