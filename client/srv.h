// The host and port of _vimp._udp.<domain>, for a server given as a domain without a port. The launcher does the
// same for what it asks over TCP (cli/src/srv.rs): the two change together.
// shortcut: one record is used (lowest priority, then highest weight), without trying the next one.
#pragma once

#include <windows.h>
#include <windns.h>

#include <string>

#pragma comment(lib, "dnsapi.lib")

namespace srv {

// False, with host and port left as they are, when there is no such record.
inline bool lookup(std::string& host, std::string& port) {
    if (host.find('.') == std::string::npos) return false;
    PDNS_RECORDA list = nullptr;
    const std::string name = "_vimp._udp." + host;
    if (DnsQuery_A(name.c_str(), DNS_TYPE_SRV, DNS_QUERY_STANDARD, nullptr, reinterpret_cast<PDNS_RECORD*>(&list),
                   nullptr) != 0)
        return false;
    PDNS_RECORDA best = nullptr;
    for (PDNS_RECORDA r = list; r; r = r->pNext) {
        if (r->wType != DNS_TYPE_SRV || !r->Data.SRV.wPort || !r->Data.SRV.pNameTarget) continue;
        const char* t = r->Data.SRV.pNameTarget;
        if (!*t || std::string(t) == ".") continue;  // "." says there is no such service
        if (!best || r->Data.SRV.wPriority < best->Data.SRV.wPriority ||
            (r->Data.SRV.wPriority == best->Data.SRV.wPriority && r->Data.SRV.wWeight > best->Data.SRV.wWeight))
            best = r;
    }
    if (best) {
        host = best->Data.SRV.pNameTarget;
        port = std::to_string(best->Data.SRV.wPort);
    }
    DnsRecordListFree(reinterpret_cast<PDNS_RECORD>(list), DnsFreeRecordList);
    return best != nullptr;
}

}  // namespace srv
