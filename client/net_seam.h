// The network seam of vimp.cpp: the UDP datagrams to and from the server, and nothing else.
// On Windows vimp.cpp defines these with Winsock. On PengVIn the game has no network, so the port defines them over
// pipes to vimp-linux-helper --relay (linux/core/relay_protocol.hpp) and builds vimp.cpp with
// VIMP_RELAY_TRANSPORT. The protocol stays in vimp.cpp either way.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Opens the way to `server` ("host" or "host:port"). false: it could not be opened (said in the log).
bool netOpen(const std::string& server);
bool netIsOpen();
// One datagram out. A datagram that cannot be sent now is lost, as on the network.
void netSend(const void* data, size_t size);
// The next datagram into `buf`. > 0: its size. <= 0: none now.
int netRecv(void* buf, size_t cap);
// Says nothing to the server; the caller sends BYE first.
void netClose();
// One HTTP/1.0 GET over TCP to host:port (the server's own HTTP port), 1.5 s to connect, send and read. `body` gets
// the whole answer, headers included, up to 32 KB. true: the connection was made (the answer may still be empty).
// Blocking: call it from a worker thread only.
bool netHttpGet(const std::string& host, const std::string& port, const std::string& path, std::string* body);
#ifdef VIMP_RELAY_TRANSPORT
// The numeric host:port a server name resolves to, asked of the helper (the game has no DNS). Empty when it fails.
std::string netResolveEndpoint(const std::string& host, const std::string& port);
#endif
// Linux only (the game has no network): runs `program` (the vimp launcher) with the network and returns what it printed
// (25 s at most). false: it could not be started. Blocking, worker thread.
// Its error output is in `out` too.
bool netRunProgram(const std::string& program, const std::vector<std::string>& args, std::string* out);
// Linux only: starts `program` with the network and lets it go on after the game closes; what it prints goes to
// `logPath`. false: it could not be started.
bool netStartDetached(const std::string& program, const std::vector<std::string>& args, const std::string& logPath);
// Linux only (the game has no network): the server's streamed files, downloaded by the helper into its own cache. The
// answer is the launcher's line: `ready<TAB>folder<TAB>revision`, `none`, or `error<TAB>why`. Blocking, worker thread.
std::string netStreamFetch(const std::string& host, const std::string& port, const std::string& server, const std::string& password);

