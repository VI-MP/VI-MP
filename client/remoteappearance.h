#pragma once
namespace remoteappearance {
struct Entry {
    std::string owner;
    uint16_t id = 0;
    uintptr_t actor = 0;
    int tone = 0;
    uint32_t color = 0, iris = 0;
    bool faceOn = false, fit = false;
    face::Shape shape{};
    playerface::Mesh mesh;
    playerskin::Session<false> skin{};
    uint64_t due = 0, meshDue = 0;
};
constexpr int limit = playerbones::remoteLimit;
Entry entries[limit]{};
int cursor = 0, active = 0;
Entity current(uint16_t id) {
    auto it = g_remotes.find(id);
    if (it == g_remotes.end() || id == kMirrorId || it->second.kind != ENTITY_PLAYER || it->second.left ||
        !it->second.spawned)
        return {};
    return it->second.ped;
}
void drop(int i) {
    auto& r = entries[i];
    playerbones::detachRemote(i);
    auto e = current(r.id);
    if (r.tone && playerface::actor(e) == r.actor) r.skin.restore(e);
    r.mesh.release(false);
    r = Entry{};
    --active;
}
void clear(const std::string& owner) {
    for (int i = 0; i < limit; ++i)
        if (!entries[i].owner.empty() && entries[i].owner == owner) drop(i);
}
bool set(const std::string& owner, uint16_t id, const face::Profile* profile, int tone, uint32_t color = 0) {
    if (color && !playeriris::choice(color)) return false;
    if (owner.empty() || tone < -100 || tone > 100) return false;
    int slot = -1;
    for (int i = 0; i < limit; ++i) {
        auto& r = entries[i];
        if (r.owner.empty()) {
            if (slot < 0) slot = i;
            continue;
        }
        if (r.id != id) continue;
        if (r.owner != owner) return false;
        slot = i;
        break;
    }
    if (!profile && !tone && !color) {
        if (slot >= 0 && !entries[slot].owner.empty()) drop(slot);
        return true;
    }
    if (slot < 0 || !playerface::supported()) return false;
    const auto actor = playerface::actor(current(id));
    if (!actor || actor == playerface::actor(pedread::local_ped())) return false;
    face::Shape shape{};
    if (profile && !face::blend(*profile, shape)) return false;
    auto& r = entries[slot];
    const bool fit = profile && !profile->legacy;
    if (!r.owner.empty()) {
        if (actor == r.actor && r.faceOn == (profile != nullptr) && r.fit == fit && r.shape == shape) {
            if (r.tone != tone) {
                if (!tone) r.skin.restore(current(id));
                r.skin.failures = 0;
                r.tone = tone;
                r.due = 0;
            }
            if (r.color != color) {
                r.color = color;
                r.iris = 0;
                r.due = 0;
            }
            return true;
        }
        drop(slot);
    }
    r.owner = owner;
    r.id = id;
    r.actor = actor;
    r.tone = tone;
    r.color = color;
    r.faceOn = profile != nullptr;
    r.fit = fit;
    r.shape = shape;
    ++active;
    return true;
}
void refresh(Entry& r, Entity e, uint64_t now) {
    auto& m = r.mesh;
    if (m.at && (!m.attached(e) || !m.matches(m.last))) m.release(false);
    if (!playerface::ready()) return;
    if (!m.at && !m.acquire(e)) {
        r.meshDue = now + 1200;
        return;
    }
    if (m.shared(r.actor)) {
        if (m.last != m.data.orig) m.release(false);
        r.meshDue = now + 1200;
        return;
    }
    if (!m.next.empty()) return;
    if (!face::sculptProfile(m.data, r.shape, m.next, m.landmarks, r.fit)) {
        m.release(false);
        r.meshDue = now + 5000;
        return;
    }
    if (!m.attached(e) || !m.replace(m.last, m.next)) {
        m.release(false);
        return;
    }
    if (!m.attached(e) || !playerface::present(m.at)) {
        if (m.replace(m.next, m.last)) playerface::present(m.at);
        m.release(false);
        return;
    }
    m.last.swap(m.next);
}
uint32_t iris(uint16_t id) {
    if (active)
        for (const auto& r : entries)
            if (r.id == id && r.iris) return r.iris;
    return 0;
}
void tick() {
    if (!active) return;
    const auto now = GetTickCount64();
    for (int n = 0; n < limit; ++n) {
        const int i = cursor;
        cursor = (cursor + 1) % limit;
        auto& r = entries[i];
        if (r.owner.empty() || now < r.due) continue;
        const auto e = current(r.id);
        if (!e.valid() || playerface::actor(e) != r.actor) {
            drop(i);
            continue;
        }
        r.due = now + 500;
        if (r.color && !r.iris) r.iris = playeriris::resolve(r.color);
        if (r.tone) r.skin.apply(r.tone, e);
        if (r.faceOn) {
            playerbones::bindRemote(i, e, r.actor, r.shape);
            if (now >= r.meshDue) refresh(r, e, now);
        }
        break;
    }
}
}
