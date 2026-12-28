// Arming a copy of another player: the weapon its player holds is given into the copy's inventory, then drawn,
// and put away when the player holds none. The decisions only, no game (arm_test.exe checks them); the game side
// is weaponsync.h.
//
// Ported from ReVIved-MP (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182), client/src/game/dedicated.rs
// (`arm` and `Arm`, its A78 and A98 notes, UNARMED), GPL-3.0-or-later, Copyright (c) the ReVIvedMP contributors.
// The "hands" hash 0x5595784F (what this build's GET_CURRENT_PED_WEAPON says for no weapon) is from gecko-vimp
// (https://github.com/Geckomacabre/vimp, commit c4a47fe), crates/vimp-asi/src/game.rs, GPL-3.0-or-later.
// Changed: written in C++ as a state machine fed with what the game says; no stand-in pistol for a weapon this game
// does not define (it is logged and left alone); the drawn weapon is read back once and drawn again at most twice.
// The second way of giving (`backupDue`, `backupGiven`; weaponsync.h's giveInternal) is VI:MP's, and so is what is done
// for a copy that lies on the ground (`lies`, `goneAtCheck`) and for one still without its weapon after the draws (kStuckLook).
#pragma once
#include <cstdint>

namespace arm {

// WEAPON_UNARMED, and what this build's GET_CURRENT_PED_WEAPON says when the hands are empty.
constexpr uint32_t kUnarmed = 0xA2719263u, kHands = 0x5595784Fu;
// Rounds a given weapon comes with, as ReVIved gives them.
constexpr uint32_t kAmmo = 120;
// How long a given weapon may take to show up in the inventory before it is given up (ms).
constexpr uint64_t kGiveWait = 5000;
// When a drawn weapon is read back (ms after the draw), and how often it is drawn again if the copy holds another.
constexpr uint64_t kCheckAfter = 1500;
constexpr int kRedraws = 2;
// A weapon given up on is given again this often (ms), kQuickRetries times, then every kSlowRetry: a copy just made,
// or a weapon whose data was not loaded yet, is not left empty-handed for good.
constexpr uint64_t kRetryEvery = 10000, kSlowRetry = 60000;
constexpr int kQuickRetries = 6;
// An armed copy's hand is read this often (ms): the game may have put its weapon away or taken it.
constexpr uint64_t kVerifyEvery = 5000;
// A copy that falls can lose its weapon, out of its inventory too, and does not take one in hand while it lies: its three
// draws were spent there, and it was left unarmed until its player held another (15 to 23 s, 4 of 5 times in the logs of
// real players, 0.4.0-beta.3). Draws made while it lies do not count, and its hand is read this soon after it is up (ms).
constexpr uint64_t kUpLook = 300;
// Drawn three times on its feet and it still holds another: its hand is read again this often (ms), kQuickRetries times,
// then every kSlowRetry.
constexpr uint64_t kStuckLook = 10000;
// A weapon given up on that the second way of giving (weaponsync.h's giveInternal) took: looked for again this soon (ms).
constexpr uint64_t kBackupLook = 1000;
// What a give asks for, in order, until the inventory takes one: the rounds, then no ammo (-1, as the title's scripts
// give a flashlight or binoculars, which have none: gecko-vimp's give_ammo), then 0.
constexpr uint32_t kGiveAmmo[3] = {kAmmo, 0xFFFFFFFFu, 0};

// The weapon node's u64 as an item hash; 0 for none (0, unarmed or empty hands).
inline uint32_t normalize(uint64_t weapon) {
    uint32_t h = static_cast<uint32_t>(weapon);
    return h == kUnarmed || h == kHands ? 0 : h;
}

// What the game says about the weapon wanted, asked only when step() needs it.
struct Facts {
    bool exists = false;     // this game defines it as a weapon item
    bool inventory = false;  // the copy has an inventory
    bool hasItem = false;    // the item is in it
};

enum Action : uint8_t {
    SAME,       // nothing to do
    PUT_AWAY,   // hold nothing: unarmed, and the weapon hidden
    GIVE,       // add the item to the inventory (with kAmmo), then wait for it
    WAIT,       // the item is on its way (or no inventory yet)
    DRAW,       // the item is there: weapons on, put it in hand
    UNKNOWN,    // this game has no such weapon: logged, not tried again until it changes
    GAVE_UP,    // given, but it never showed up in kGiveWait: logged, not tried again until it changes
};

inline const char* name(Action a) {
    switch (a) {
    case SAME: return "same";
    case PUT_AWAY: return "put away";
    case GIVE: return "give";
    case WAIT: return "wait";
    case DRAW: return "draw";
    case UNKNOWN: return "unknown";
    case GAVE_UP: return "gave up";
    }
    return "?";
}

struct State {
    uint32_t shown = 0;       // what the copy holds, or was last given up on (0: nothing)
    uint32_t arming = 0;      // being given (0: none)
    uint64_t since = 0;       // when it was given
    uint64_t checkAt = 0;     // a drawn weapon is read back then (0: no check due)
    int redraws = 0;
    uint32_t target = 0;      // the weapon the tries below are for
    bool failed = false;      // given up on (tried again later), and when
    uint64_t failedAt = 0;
    int retries = 0;
    bool unknown = false;     // this game does not define it
    bool stuck = false;       // drawn kRedraws + 1 times and the copy still holds another
    uint64_t verifyAt = 0;    // when the hand is read next (0: not armed)
    bool backupTried = false; // the second way of giving was tried for target (once per weapon)
    bool lookSoon = false;    // ... and took it: tried again after kBackupLook, not kRetryEvery
    bool lay = false;         // it lay on the ground at the last lies()
    int stuckLooks = 0;       // how often its hand was read since it was left without
    int spent = 0;            // the draws that count on for a weapon given again (goneAtCheck)

    // The copy does not hold what its player does, and the last try to make it failed.
    bool wrong() const { return failed || unknown || stuck; }

    // A weapon given up on: true when it is time to give it again (step() then gives it).
    bool retry(uint32_t want, uint64_t now) {
        if (!failed || !want || want != shown || arming) return false;
        if (now - failedAt < (lookSoon ? kBackupLook : retries < kQuickRetries ? kRetryEvery : kSlowRetry)) return false;
        if (!lookSoon) ++retries;
        lookSoon = false;
        failed = false;
        shown = 0;
        return true;
    }

    // Given up on, and the second way of giving not tried yet for this weapon: weaponsync.h tries it now.
    bool backupDue() const { return failed && !backupTried && target && target == shown; }
    // The second way was tried (at a give the inventory refused, or after a give-up); `took`: it says it gave the
    // weapon, so a give-up is looked at again in kBackupLook.
    void backupGiven(bool took) {
        backupTried = true;
        lookSoon = took && failed;
    }

    // An armed copy at rest: whether its hand is due a look, and the look. true: it holds something else, draw again.
    bool verifyDue(uint64_t now) const {
        return shown && !arming && !failed && !unknown && !checkAt && verifyAt && now >= verifyAt;
    }
    bool verify(uint32_t held, uint64_t now) {
        verifyAt = now + kVerifyEvery;
        if (held == shown) {
            stuck = false;
            return false;
        }
        // One left without its weapon gets one draw a look, not three.
        redraws = stuck ? kRedraws : 0;
        checkAt = now + kCheckAfter;
        return true;
    }
    // The weapon is gone from the copy's inventory: given again by the next step().
    void lost() {
        shown = 0;
        checkAt = 0;
        verifyAt = 0;
        spent = 0;
    }
    // The same, found at a check after a draw. The draws so far count on: one taken each time it is given ends too.
    void goneAtCheck() {
        const int n = redraws;
        lost();
        spent = n;
    }

    // Whether the copy lies on the ground or gets up, told every frame it is armed.
    void lies(bool now_, uint64_t now) {
        if (lay && !now_ && shown && !arming && !failed && !unknown) {
            redraws = 0;
            stuckLooks = 0;
            stuck = false;
            checkAt = 0;
            verifyAt = now + kUpLook;
        }
        lay = now_;
    }

    // Whether step() has anything to do for `want` (normalized): the facts are only asked then.
    bool busy(uint32_t want) const { return want != shown || arming != 0; }

    // One frame. `want` is normalized(); `f` is asked only when busy(want).
    Action step(uint32_t want, uint64_t now, const Facts& f) {
        if (!busy(want)) return SAME;
        if (want != target) {
            target = want;
            retries = 0;
            failed = unknown = stuck = false;
            backupTried = lookSoon = false;
            stuckLooks = spent = 0;
        }
        if (want == 0) {
            shown = 0;
            arming = 0;
            checkAt = 0;
            verifyAt = 0;
            return PUT_AWAY;
        }
        if (!f.exists) {
            shown = want;  // not tried again every frame
            arming = 0;
            checkAt = 0;
            verifyAt = 0;
            unknown = true;
            return UNKNOWN;
        }
        if (!f.inventory) return WAIT;
        if (arming == want) {
            if (!f.hasItem) {
                if (now - since > kGiveWait) {
                    arming = 0;
                    shown = want;
                    checkAt = 0;
                    verifyAt = 0;
                    failed = true;
                    failedAt = now;
                    return GAVE_UP;
                }
                return WAIT;
            }
            arming = 0;
            shown = want;
            checkAt = now + kCheckAfter;
            redraws = spent;
            spent = 0;
            failed = stuck = false;
            verifyAt = now + kVerifyEvery;
            return DRAW;
        }
        arming = want;
        since = now;
        // Already carried: drawn next frame without giving it again.
        return f.hasItem ? WAIT : GIVE;
    }

    // After a draw: once checkAt is past, what the copy holds (normalized). true: draw it again now.
    bool checkDue(uint64_t now) const { return checkAt && now >= checkAt; }
    bool check(uint32_t held, uint64_t now) {
        if (!checkDue(now)) return false;
        if (held == shown || (!lay && redraws >= kRedraws)) {
            checkAt = 0;
            stuck = held != shown;
            if (!stuck) stuckLooks = 0;
            verifyAt = now + (!stuck ? kVerifyEvery : ++stuckLooks <= kQuickRetries ? kStuckLook : kSlowRetry);
            return false;
        }
        if (!lay) ++redraws;
        checkAt = now + kCheckAfter;
        return true;
    }
};

}  // namespace arm
