// VI:MP's host interface (client/host/host.h) on Linux, over the mod's own functions (src/api.rs, compat/, port/).
#include "host/host.h"

extern "C" {
void scriptRegister(HMODULE module, void (*main)());
void scriptUnregister(HMODULE module);
void scriptWait(DWORD ms);
void nativeInit(uint64_t id);
void nativePush64(uint64_t cell);
uint64_t* nativeCall();
BOOL nativeExists(uint64_t id);
void keyboardHandlerRegister(vimp::host::KeyboardHandler handler);
void keyboardHandlerUnregister(vimp::host::KeyboardHandler handler);
void blockGameInput(uint32_t what);
BOOL getPadState(vimp::host::PadState* out);
void drawRect(float x, float y, float w, float h, uint32_t rgba);
void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align);
int createTexture(const char* utf8Path);
void drawImage(int texture, float x, float y, float w, float h, float opacity);
void showNotification(const char* utf8);
BOOL spawnObject(uint64_t modelKey, Vector3 pos, Object* out);
BOOL spawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out);
BOOL spawnPed(uint64_t modelKey, Vector3 pos, float heading, Ped* out);
uint32_t getGameVersion();
void* getGameBase();
}

namespace vimp::host {

void start(HMODULE) {}  // PengVIn starts the scripts; there is no game to find or hook

void registerScript(HMODULE module, void (*main)()) { ::scriptRegister(module, main); }
void unregisterScripts(HMODULE module) { ::scriptUnregister(module); }
void waitScript(DWORD ms) { ::scriptWait(ms); }

void beginNative(uint64_t id) { ::nativeInit(id); }
void pushCell(uint64_t cell) { ::nativePush64(cell); }
uint64_t* runNative() { return ::nativeCall(); }
BOOL hasNative(uint64_t id) { return ::nativeExists(id); }

void addKeyboardHandler(KeyboardHandler handler) { ::keyboardHandlerRegister(handler); }
void removeKeyboardHandler(KeyboardHandler handler) { ::keyboardHandlerUnregister(handler); }
void blockInput(uint32_t what) { ::blockGameInput(what); }
BOOL readPads(PadState* out) { return ::getPadState(out); }

void drawRect(float x, float y, float w, float h, uint32_t rgba) { ::drawRect(x, y, w, h, rgba); }
void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align) {
    ::drawText(utf8, x, y, size, rgba, align);
}
int loadTexture(const char* utf8Path) { return ::createTexture(utf8Path); }
void drawImage(int texture, float x, float y, float w, float h, float opacity) {
    ::drawImage(texture, x, y, w, h, opacity);
}
void showNotification(const char* utf8) { ::showNotification(utf8); }

BOOL spawnObject(uint64_t modelKey, Vector3 pos, Object* out) { return ::spawnObject(modelKey, pos, out); }
BOOL spawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out) {
    return ::spawnVehicle(modelKey, pos, heading, out);
}
BOOL spawnPed(uint64_t modelKey, Vector3 pos, float heading, Ped* out) {
    return ::spawnPed(modelKey, pos, heading, out);
}

uint32_t gameBuild() { return ::getGameVersion(); }
uint8_t* gameBase() { return static_cast<uint8_t*>(::getGameBase()); }

}  // namespace vimp::host
