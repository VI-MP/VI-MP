#pragma once
#include <cstdint>
#include <string>

#include "js.h"

constexpr uint32_t kVimpJsAbi = 1;

struct VimpJsApi {
    uint32_t abi;
    bool (*init)(const std::string&, const js::Env&, std::string&);
    bool (*ready)();
    std::string (*version)();
    std::string (*start)(const std::string&);
    std::string (*run)(const std::string&, const std::string&, const std::string&);
    void (*stop)(const std::string&);
    bool (*ref)(const std::string&, const std::string&, const std::string&, const std::string&, std::string&);
    void (*tick)(const std::string&);
};

extern "C" const VimpJsApi* vimp_js_api();
