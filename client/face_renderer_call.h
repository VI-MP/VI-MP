// Adapted from Modmee Character Editor (GPL-3.0-or-later), see THIRD_PARTY.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace renderer_call {

enum class Name : uint8_t {
    Unknown, Zero, Stack,
    Owner, Copy, Buffer,
    Count, Kind, Stride, Length, Memory,
    SlotA, SlotSize, SlotB,
    WindowA, WindowSize, WindowB, Windows,
};
struct Value {
    Name name = Name::Unknown;
    int64_t at = 0;
    bool operator==(const Value& b) const { return name == b.name && at == b.at; }
    bool operator!=(const Value& b) const { return !(*this == b); }
};
struct Found {
    uintptr_t filled = 0, note = 0;
};

class Walk {
    enum class Step : uint8_t { Stop, Next, Call, CallThrough, Return };
    struct Operand {
        bool isReg = false, rip = false, named = true;
        uint8_t reg = 0, rm = 0;
        int32_t disp = 0;
    };
    struct Kept {
        int64_t at;
        Value v;
    };

    const uint8_t* code;
    size_t n, pc = 0;
    Value reg[16]{};
    Kept kept[32]{};
    size_t used = 0;
    Name looked = Name::Unknown;
    bool memoryChecked = false, lengthChecked = false, oneExit = true;
    int64_t leaves = -1;
    int64_t target = 0;

    Walk(const uint8_t* c, size_t size) : code(c), n(size) { reg[4] = {Name::Stack}; }

    Value onStack(int64_t at) const
    {
        for (size_t i = 0; i < used; ++i)
            if (kept[i].at == at) return kept[i].v;
        return {};
    }
    void keep(int64_t at, Value v, int32_t bytes)
    {
        size_t k = 0;
        for (size_t i = 0; i < used; ++i)
            if (kept[i].at + 8 <= at || at + bytes <= kept[i].at) kept[k++] = kept[i];
        used = k;
        if (bytes == 8 && v.name != Name::Unknown && used < sizeof kept / sizeof *kept) kept[used++] = {at, v};
    }
    bool store(const Operand& o, Value v, int32_t bytes)
    {
        if (!o.named || o.rip || reg[o.rm].name != Name::Stack) return false;
        keep(reg[o.rm].at + o.disp, v, bytes);
        return true;
    }
    template <class Slot>
    Value load(const Operand& o, int32_t bytes, uintptr_t next, Slot& slot) const
    {
        if (!o.named) return {};
        if (o.rip) return bytes == 8 ? Value{slot(next + intptr_t(o.disp))} : Value{};
        const Value from = reg[o.rm];
        if (from.name == Name::Stack) return bytes == 8 ? onStack(from.at + o.disp) : Value{};
        const auto is = [&](Name base, int32_t disp, int32_t size) {
            return from.name == base && o.disp == disp && bytes == size;
        };
        if (is(Name::Owner, 32, 8)) return {Name::Copy};
        if (is(Name::Copy, 32, 8)) return {Name::Buffer};
        if (is(Name::Buffer, 24, 8)) return {Name::Memory};
        if (is(Name::Buffer, 8, 4)) return {Name::Count};
        if (is(Name::Buffer, 12, 2) || is(Name::Buffer, 12, 4)) return {Name::Kind};
        if (is(Name::SlotA, 0, 8)) return {Name::WindowA};
        if (is(Name::SlotSize, 0, 8)) return {Name::WindowSize};
        if (is(Name::SlotB, 0, 8)) return {Name::WindowB};
        return {};
    }
    static Value low(Value v)
    {
        const bool fits = v.name == Name::Zero || v.name == Name::Count || v.name == Name::Kind || v.name == Name::Stride;
        return fits ? v : Value{};
    }
    static Value masked(Value v, int32_t with) { return v.name == Name::Kind && with == 0xFFF ? Value{Name::Stride} : Value{}; }

    bool operand(size_t& p, uint8_t rex, Operand& o) const
    {
        if (p >= n) return false;
        const uint8_t m = code[p++], mod = m >> 6;
        o.reg = uint8_t((m >> 3 & 7) | (rex & 4) << 1);
        o.rm = uint8_t((m & 7) | (rex & 1) << 3);
        if (mod == 3) {
            o.isReg = true;
            return true;
        }
        if ((m & 7) == 4) {
            if (p >= n) return false;
            const uint8_t s = code[p++];
            if ((s & 7) == 5 && mod == 0) return false;
            o.rm = uint8_t((s & 7) | (rex & 1) << 3);
            o.named = ((s >> 3 & 7) | (rex & 2) << 2) == 4;
        } else if ((m & 7) == 5 && mod == 0) {
            o.rip = true;
        }
        const size_t k = mod == 1 ? 1 : mod == 2 || o.rip ? 4 : 0;
        return number(p, k, o.disp);
    }
    bool number(size_t& p, size_t bytes, int32_t& out) const
    {
        if (n < bytes || p > n - bytes) return false;
        if (bytes == 1) out = int8_t(code[p]);
        if (bytes == 4) memcpy(&out, code + p, 4);
        p += bytes;
        return true;
    }
    Step next(size_t p)
    {
        pc = p;
        return reg[4].name == Name::Stack ? Step::Next : Step::Stop;
    }
    Step leave(size_t p, int32_t by)
    {
        const int64_t to = int64_t(p) + by;
        if (to < int64_t(p) || to >= int64_t(n)) return Step::Stop;
        return next(size_t(to));
    }
    Step branch(size_t p, int32_t by, bool ifZero)
    {
        const Name what = looked;
        if (what != Name::Copy && what != Name::Buffer && what != Name::Memory && what != Name::Length) return Step::Stop;
        if (what == Name::Memory || what == Name::Length) {
            const int64_t to = ifZero ? int64_t(p) + by : int64_t(p);
            if (leaves != -1 && leaves != to) oneExit = false;
            leaves = to;
            (what == Name::Memory ? memoryChecked : lengthChecked) = true;
        }
        return ifZero ? next(p) : leave(p, by);
    }

    template <class Slot>
    Step step(uintptr_t at, Slot& slot)
    {
        size_t p = pc;
        const bool word = p < n && code[p] == 0x66;
        if (word) ++p;
        uint8_t rex = 0;
        if (p < n && (code[p] & 0xF0) == 0x40) rex = code[p++];
        if (p >= n) return Step::Stop;
        const bool wide = rex & 8;
        const int32_t size = wide ? 8 : 4;
        const uint8_t op = code[p++];
        Operand o;
        int32_t by = 0;
        if (op == 0xC5 && !word && !rex && p+2 <= n && code[p]==0xF9 && code[p+1]==0x7F) {
            p+=2;
            if (!operand(p,0,o) || o.isReg || !store(o,{},16)) return Step::Stop;
            return next(p);
        }
        if (op == 0x0F) {
            if (p >= n) return Step::Stop;
            const uint8_t second = code[p++];
            if (second == 0x1F) return operand(p, rex, o) ? next(p) : Step::Stop;
            if (word) return Step::Stop;
            switch (second) {
            case 0x84:
            case 0x85: return number(p, 4, by) ? branch(p, by, second == 0x84) : Step::Stop;
            case 0xB7:
                if (!operand(p, rex, o)) return Step::Stop;
                reg[o.reg] = o.isReg ? (reg[o.rm].name == Name::Kind ? reg[o.rm] : Value{}) : load(o, 2, at + p, slot);
                return next(p);
            case 0xAF: {
                if (!operand(p, rex, o)) return Step::Stop;
                const Name a = reg[o.reg].name, b = o.isReg ? reg[o.rm].name : Name::Unknown;
                const bool both = wide && ((a == Name::Count && b == Name::Stride) || (a == Name::Stride && b == Name::Count));
                reg[o.reg] = {both ? Name::Length : Name::Unknown};
                looked = Name::Unknown;
                return next(p);
            }
            case 0x10:
            case 0x28: return operand(p, rex, o) ? next(p) : Step::Stop;
            case 0x11:
            case 0x29: return operand(p, rex, o) && (o.isReg || store(o, {}, 16)) ? next(p) : Step::Stop;
            default: return Step::Stop;
            }
        }
        if (op == 0x90) return next(p);
        if (word) return Step::Stop;
        if (op >= 0x50 && op <= 0x5F) {
            const int r = (op & 7) | (rex & 1) << 3;
            if (r == 4) return Step::Stop;
            if (op < 0x58) {
                reg[4].at -= 8;
                keep(reg[4].at, reg[r], 8);
            } else {
                reg[r] = onStack(reg[4].at);
                reg[4].at += 8;
            }
            return next(p);
        }
        if (op >= 0xB8 && op <= 0xBF) {
            reg[(op & 7) | (rex & 1) << 3] = {};
            p += wide ? 8 : 4;
            return p <= n ? next(p) : Step::Stop;
        }
        switch (op) {
        case 0x89:
            if (!operand(p, rex, o)) return Step::Stop;
            if (o.isReg)
                reg[o.rm] = wide ? reg[o.reg] : low(reg[o.reg]);
            else if (!store(o, reg[o.reg], size))
                return Step::Stop;
            return next(p);
        case 0x8B:
            if (!operand(p, rex, o)) return Step::Stop;
            reg[o.reg] = !o.isReg ? load(o, size, at + p, slot) : wide ? reg[o.rm] : low(reg[o.rm]);
            return next(p);
        case 0x8D: {
            if (!operand(p, rex, o) || o.isReg) return Step::Stop;
            const Value from = o.rip || !o.named || !wide ? Value{} : reg[o.rm];
            reg[o.reg] = from.name == Name::Stack ? Value{Name::Stack, from.at + o.disp} : Value{};
            return next(p);
        }
        case 0x85:
            if (!operand(p, rex, o)) return Step::Stop;
            looked = o.isReg && o.rm == o.reg && wide ? reg[o.rm].name : Name::Unknown;
            return next(p);
        case 0x31:
        case 0x33:
            if (!operand(p, rex, o) || !o.isReg) return Step::Stop;
            reg[op == 0x31 ? o.rm : o.reg] = {o.rm == o.reg ? Name::Zero : Name::Unknown};
            looked = Name::Unknown;
            return next(p);
        case 0x25:
            if (!number(p, 4, by)) return Step::Stop;
            reg[0] = masked(reg[0], by);
            looked = Name::Unknown;
            return next(p);
        case 0x81:
        case 0x83: {
            if (!operand(p, rex, o) || !number(p, op == 0x81 ? 4 : 1, by)) return Step::Stop;
            const int what = o.reg & 7;
            looked = Name::Unknown;
            if (what == 7) return next(p);
            if (!o.isReg || (what != 0 && what != 4 && what != 5)) return Step::Stop;
            Value& v = reg[o.rm];
            if (what == 4)
                v = masked(v, by);
            else if (wide && v.name == Name::Stack && by >= 0 && by <= 0x10000)
                v.at += what ? -by : by;
            else
                v = {};
            return next(p);
        }
        case 0xC7:
            if (!operand(p, rex, o) || (o.reg & 7) || !number(p, 4, by)) return Step::Stop;
            if (o.isReg)
                reg[o.rm] = {by ? Name::Unknown : Name::Zero};
            else if (!store(o, {}, size))
                return Step::Stop;
            return next(p);
        case 0x74:
        case 0x75: return number(p, 1, by) ? branch(p, by, op == 0x74) : Step::Stop;
        case 0xEB: return number(p, 1, by) ? leave(p, by) : Step::Stop;
        case 0xE9: return number(p, 4, by) ? leave(p, by) : Step::Stop;
        case 0xE8:
            if (!number(p, 4, by)) return Step::Stop;
            target = int64_t(p) + by;
            return next(p) == Step::Next ? Step::Call : Step::Stop;
        case 0xFF:
            if (!operand(p, rex, o) || (o.reg & 7) != 2) return Step::Stop;
            return next(p) == Step::Next ? Step::CallThrough : Step::Stop;
        case 0xC3: return reg[4] == Value{Name::Stack} ? Step::Return : Step::Stop;
        default: return Step::Stop;
        }
    }
    void called()
    {
        for (const int r : {0, 1, 2, 8, 9, 10, 11}) reg[r] = {};
        looked = Name::Unknown;
    }
    bool windows(Value v) const
    {
        return v.name == Name::Stack && onStack(v.at).name == Name::WindowA && onStack(v.at + 8).name == Name::WindowSize &&
               onStack(v.at + 16).name == Name::WindowB;
    }

public:
    template <class Slot>
    static bool callback(const uint8_t* code, size_t n, uintptr_t at, Slot&& slot, Found& out)
    {
        Walk w(code, n);
        w.reg[1] = {Name::Owner};
        bool filledByGame = false;
        Found f;
        for (int i = 0; i < 128; ++i) {
            const Name a = w.reg[1].name;
            switch (w.step(at, slot)) {
            case Step::Next: break;
            case Step::CallThrough:
                if (filledByGame || a != Name::Owner) return false;
                filledByGame = true;
                w.called();
                break;
            case Step::Call: {
                if (!filledByGame || f.filled) return false;
                const uintptr_t to = at + intptr_t(w.target);
                const Name b = w.reg[2].name, c = w.reg[8].name;
                if (w.windows(w.reg[1]) && !f.note)
                    (b == Name::Memory && c == Name::Length ? f.filled : f.note) = to;
                else if (f.note && a == Name::Memory && b == Name::Length && w.memoryChecked && w.lengthChecked)
                    f.filled = to;
                else
                    return false;
                w.called();
                break;
            }
            case Step::Return:
                if (!f.filled) return false;
                out = f;
                return true;
            case Step::Stop: return false;
            }
        }
        return false;
    }
    static bool filled(const uint8_t* code, size_t n, bool withWindows)
    {
        Walk w(code, n);
        w.reg[1] = {withWindows ? Name::Windows : Name::Memory};
        w.reg[2] = {withWindows ? Name::Memory : Name::Length};
        if (withWindows) w.reg[8] = {Name::Length};
        const auto none = [](uintptr_t) { return Name::Unknown; };
        for (int i = 0; i < 64; ++i) {
            if (w.step(0, none) != Step::Next) return false;
            if (w.lengthChecked && (w.memoryChecked || !withWindows)) return w.oneExit;
        }
        return false;
    }
};

}
