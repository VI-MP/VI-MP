#include "fastrespawn.h"
#include <cstdio>
#include <initializer_list>
#include <limits>

using namespace fastrespawn;
static int failures = 0;
static void check(bool ok, const char* text) {
    std::printf("%s %s\n", ok ? "ok" : "FAIL", text);
    if (!ok) ++failures;
}
static Sample live() { return {true, true, true, false, true, true, false, true, 1, 2, 3}; }
static Sample dead() { auto s = live(); s.live = false; s.dead = true; return s; }
static void arm(Experiment& e, uint64_t t = 0) {
    for (uint64_t n = t; n <= t + kLiveMs; n += 250) e.step(n, live());
}
static Action frame(Experiment& e, uint64_t n, Sample s) {
    Action a = e.step(n, s);
    if (e.drawing()) e.submitted(n);
    return a;
}
static Action runDeath(Experiment& e, uint64_t t) {
    Action out = Action::None;
    for (uint64_t n = t; n <= t + kDeadMs + kScreenMs; n += 250) {
        Action a = frame(e, n, dead());
        if (a != Action::None) out = a;
    }
    return out;
}
static Sample environmentSample(Environment state) {
    auto s = dead(); s.eligible = state.eligible; s.settled = state.settled; s.permanent = state.permanent;
    return s;
}
int main() {
    Fade fade;
    check(fade.step(100, true, true) == 0.f, "no blackout before a successful call");
    fade.start(100, dead());
    check(fade.step(100, true, false) == 1.f && fade.step(300, true, false) == 1.f,
          "blackout begins after call while waiting for coherent life");
    check(fade.step(400, true, true) == 1.f && fade.step(800, true, true) == 1.f &&
          fade.step(1200, true, true) == 1.f && fade.step(1399, true, true) == 1.f &&
          fade.step(1400, true, true) == 1.f, "black is held one second after coherent life");
    check(fade.step(1775, true, true) == 0.75f && fade.step(2150, true, true) == 0.5f &&
          fade.step(2525, true, true) == 0.25f && fade.step(2899, true, true) > 0.f &&
          fade.step(2900, true, true) == 0.f && !fade.active, "fade runs continuously for 1500 ms");
    fade.start(100, dead());
    for (uint64_t t = 100; t < 4100; t += 250) check(fade.step(t, true, false) == 1.f, "blackout stays bounded while awaiting life");
    check(fade.step(4100, true, false) == 0.f && !fade.active, "missing recovery clears blackout at four seconds");
    fade.start(100, dead());
    for (uint64_t t = 100; t <= 1600; t += 250) fade.step(t, true, false);
    for (uint64_t t = 1850; t <= 3850; t += 250) fade.step(t, true, true);
    check(fade.step(4099, true, true) > 0.f && fade.step(4100, true, true) == 0.f,
          "four-second cap also applies when recovery arrives too late for full fade");
    fade.start(100, dead()); fade.step(100, true, false);
    check(fade.step(200, false, false) == 0.f && !fade.active, "disable or lost context immediately clears blackout");
    fade.start(100, dead()); fade.step(100, true, false);
    check(fade.step(601, true, false) == 0.f, "frame gap clears blackout");
    fade.start(100, dead()); fade.step(100, true, false);
    check(fade.step(99, true, false) == 0.f, "clock regression clears blackout");
    fade.start(100, dead()); fade.step(100, true, true);
    check(fade.step(200, true, false) == 0.f && !fade.active, "incoherent life during fade clears blackout");
    fade.start(300, dead()); fade.cancel();
    check(fade.step(300, true, false) == 0.f, "native failure explicitly clears blackout");
    Experiment fadeRun; arm(fadeRun);
    check(runDeath(fadeRun, 2250) == Action::Resurrect, "fade integration starts after one resurrection");
    Fade integrated; integrated.start(6750, dead());
    float alpha = integrated.step(6750, fadeContext(integrated, fadeRun, Action::Resurrect, dead()), false);
    check(alpha == 1.f, "actual watching state permits blackout");
    for (uint64_t t = 7000; t <= 9500; t += 250) {
        auto s = live();
        Action action = frame(fadeRun, t, s);
        if (action == Action::Recovered && integrated.active) integrated.recovered = true;
        alpha = integrated.step(t, fadeContext(integrated, fadeRun, action, s), true);
        if (t == 8000) check(action == Action::Recovered && alpha == 1.f,
                             "one-second recovery observation cannot cut off the requested hold");
        if (t == 8750) check(alpha == 0.5f, "fade continues after recovery observation ends");
    }
    check(alpha == 0.f && !integrated.active, "integrated fade finishes despite one-second observation");
    Experiment fadeChanged; arm(fadeChanged); runDeath(fadeChanged, 2250);
    Fade changedFade; changedFade.start(6750, dead());
    for (uint64_t t = 7000; t <= 8000; t += 250) {
        auto s = live(); Action a = frame(fadeChanged, t, s);
        if (a == Action::Recovered) changedFade.recovered = true;
        changedFade.step(t, fadeContext(changedFade, fadeChanged, a, s), true);
    }
    auto otherPed = live(); otherPed.pedA++;
    frame(fadeChanged, 8250, otherPed);
    check(!fadeContext(changedFade, fadeChanged, Action::None, otherPed), "ped change after recovery cancels fade even after rearm");
    auto fadeOtherSession = live(); fadeOtherSession.session++;
    check(!fadeContext(changedFade, fadeChanged, Action::None, fadeOtherSession), "session change after recovery cancels fade");
    auto blockedUi = live(); blockedUi.safe = false;
    check(!fadeContext(changedFade, fadeChanged, Action::None, blockedUi), "display loss after recovery cancels fade");
    auto disabledAfter = live(); disabledAfter.enabled = false;
    check(!fadeContext(changedFade, fadeChanged, Action::None, disabledAfter), "disable after recovery cancels fade");
    auto deathAgain = dead();
    check(!fadeContext(changedFade, fadeChanged, Action::None, deathAgain), "new death after recovery cancels fade");
    check(policy(true, "") == Policy::Off && policy(true, "off") == Policy::Off &&
          policy(true, "0") == Policy::Off && policy(false, "death") == Policy::Off &&
          policy(true, "death") == Policy::Death, "automatic recovery needs local consent and explicit server death policy");
    check(policy(true, "on") == Policy::Invalid && policy(true, "spawn") == Policy::Invalid &&
          policy(true, "1,2,3") == Policy::Invalid, "unsupported destinations never silently use death location");
    Experiment operatorToggle; arm(operatorToggle);
    frame(operatorToggle, 2250, dead()); frame(operatorToggle, 2500, dead()); frame(operatorToggle, 2750, dead());
    check(presentation(operatorToggle, 2750).notice == Notice::Countdown &&
          presentation(operatorToggle, 2750).seconds > 0, "countdown only starts after confirmed rest");
    auto serverOff = dead(); serverOff.enabled = policy(true, "off") == Policy::Death;
    check(frame(operatorToggle, 3000, serverOff) == Action::Stopped && !operatorToggle.drawing(),
          "server off during countdown removes screen without resurrection");
    Experiment localToggle; arm(localToggle); frame(localToggle, 2250, dead());
    auto consentOff = dead(); consentOff.enabled = policy(false, "death") == Policy::Death;
    check(frame(localToggle, 2500, consentOff) == Action::Stopped && !localToggle.drawing() &&
          frame(localToggle, 2750, dead()) == Action::None && !localToggle.drawing(),
          "local F2 opt-out cancels and cannot restart the same death");
    check(frame(operatorToggle, 3250, dead()) == Action::None && !operatorToggle.drawing(),
          "server on again during same death cannot restart recovery");
    arm(operatorToggle, 3500);
    check(runDeath(operatorToggle, 5750) == Action::Resurrect, "stable life and new death permit recovery after operator change");
    check(presentation(operatorToggle, 10250).notice == Notice::Requested &&
          presentation(operatorToggle, 10250).seconds == 0, "requested state never displays zero second countdown");
    check(frame(operatorToggle, 10500, serverOff) == Action::Stopped && !operatorToggle.drawing(),
          "off during post-call observation does not retry or leave screen stuck");
    Experiment viewState; arm(viewState); frame(viewState, 2250, dead());
    check(presentation(viewState, 2250).notice == Notice::Preparing, "early death panel has no invented countdown");
    auto viewAir = dead(); viewAir.eligible = viewAir.settled = false;
    frame(viewState, 2500, viewAir);
    check(presentation(viewState, 2500).notice == Notice::Preparing, "air shows preparation without advancing countdown");
    auto viewHazard = viewAir; viewHazard.permanent = true;
    frame(viewState, 2750, viewHazard);
    check(presentation(viewState, 2750).notice == Notice::Fallback, "permanent refusal leaves normal game recovery explicit");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(classifyEnvironment(false, false, false, false, false, 0.5f, 1.f).settled &&
          classifyEnvironment(false, false, false, false, false, 0.f, -0.25f).settled,
          "rest uses existing finite height and speed bounds");
    check(!classifyEnvironment(false, false, false, false, false, 0.51f, 0.f).settled &&
          !classifyEnvironment(false, false, false, false, false, 0.f, 1.01f).settled &&
          !classifyEnvironment(false, false, false, false, false, 0.f, -0.26f).settled,
          "height alone or low speed alone cannot establish rest");
    check(classifyEnvironment(false, false, false, false, false, nan, 0.f).permanent &&
          classifyEnvironment(false, false, false, false, false, 0.f, nan).permanent &&
          classifyEnvironment(false, false, false, false, false, -1.f, 0.f).permanent,
          "invalid motion readings disqualify rather than establish rest");
    check(!classifyEnvironment(false, true, false, false, false, 0.f, 0.f).settled &&
          !classifyEnvironment(false, false, false, true, false, 0.f, 0.f).settled &&
          !classifyEnvironment(false, false, false, false, true, 0.f, 0.f).settled,
          "air falling and ragdoll each block rest even at low height and speed");
    Experiment off;
    auto disabled = live(); disabled.enabled = false;
    check(off.step(0, disabled) == Action::None && off.phase == Phase::Locked, "off never arms");
    Experiment alreadyDead;
    for (uint64_t n = 0; n <= 3000; n += 250) alreadyDead.step(n, dead());
    check(alreadyDead.phase == Phase::Locked, "already dead cannot arm");

    Experiment e; arm(e);
    check(e.phase == Phase::Ready, "stable life arms");
    Experiment consoleChat;
    auto consoleLife = live(); consoleLife.safe = false;
    for (uint64_t n = 0; n <= 2000; n += 100) consoleChat.step(n, consoleLife);
    check(consoleChat.phase == Phase::Ready && !consoleChat.drawing(),
          "covered live observation arms without drawing or mutation");
    for (uint64_t n = 2100; n < 2776; n += 100) consoleChat.step(n, live());
    auto traceChat = live(); traceChat.chatOpen = true;
    for (uint64_t n = 2776; n < 5083; n += 100) consoleChat.step(n, traceChat);
    check(frame(consoleChat, 5083, dead()) == Action::None && consoleChat.drawing(),
          "console then 676 ms free then 2307 ms chat preserves observed life");
    auto traceAir = dead(); traceAir.eligible = false; traceAir.settled = false;
    frame(consoleChat, 5113, traceAir);
    check(!consoleChat.disqualified && consoleChat.drawing() && !consoleChat.confirmed,
          "air 30 ms after death waits for rest without permanently disqualifying");
    for (uint64_t n = 5213; n < 8913; n += 100)
        check(frame(consoleChat, n, traceAir) != Action::Resurrect, "trace air never permits resurrection");
    for (uint64_t n = 8913; n < 13413; n += 100)
        check(frame(consoleChat, n, dead()) != Action::Resurrect, "trace requires full rest interval after air clears");
    check(frame(consoleChat, 13413, dead()) == Action::Resurrect,
          "trace can recover after 3.8 seconds airborne then 4.5 seconds observed rest");
    Experiment partialChat;
    for (uint64_t n = 0; n <= 600; n += 100) partialChat.step(n, live());
    auto partialTyping = live(); partialTyping.chatOpen = true;
    partialChat.step(676, partialTyping);
    for (uint64_t n = 776; n <= 1976; n += 100) partialChat.step(n, partialTyping);
    check(partialChat.phase == Phase::Locked, "chat does not shorten two seconds of observed life");
    partialChat.step(2076, partialTyping);
    check(partialChat.phase == Phase::Ready, "chat completes an already-started live interval");
    auto partialDead = dead(); partialDead.chatOpen = true;
    check(frame(partialChat, 2176, partialDead) == Action::None && !partialChat.drawing() &&
          frame(partialChat, 2276, dead()) == Action::None && partialChat.drawing(),
          "chat-completed interval also handles death before chat closure");
    Experiment coveredGap; arm(coveredGap);
    coveredGap.step(2750, consoleLife);
    check(coveredGap.phase == Phase::Locked, "covered observation cannot bypass a frame gap");
    Experiment coveredSession; arm(coveredSession);
    auto newSession = consoleLife; newSession.session++;
    coveredSession.step(2250, newSession);
    check(coveredSession.phase == Phase::Locked, "covered observation cannot bypass a session change");
    Experiment coveredPed; arm(coveredPed);
    auto newPed = consoleLife; newPed.pedA++;
    coveredPed.step(2250, newPed);
    check(coveredPed.phase == Phase::Locked, "covered observation cannot bypass a ped change");
    Experiment coveredDisconnect; arm(coveredDisconnect);
    auto disconnected = consoleLife; disconnected.available = false;
    coveredDisconnect.step(2250, disconnected);
    check(coveredDisconnect.phase == Phase::Locked, "covered observation cannot bypass unavailable player");
    Experiment chatKill; arm(chatKill);
    auto typing = live(); typing.chatOpen = true;
    for (uint64_t n = 2250; n <= 3250; n += 250) chatKill.step(n, typing);
    check(frame(chatKill, 3500, dead()) == Action::None && chatKill.drawing(),
          "chat /kill preserves a witnessed alive-to-dead transition");
    Experiment chatRace; arm(chatRace);
    auto racingDeath = dead(); racingDeath.chatOpen = true;
    check(frame(chatRace, 2250, racingDeath) == Action::None && !chatRace.drawing() &&
          frame(chatRace, 2500, dead()) == Action::None && chatRace.drawing(),
          "death before chat closes waits safely for the next frame");
    Experiment chatDead; arm(chatDead);
    auto deathWithChat = dead(); deathWithChat.chatOpen = true;
    check(frame(chatDead, 2250, deathWithChat) == Action::None && !chatDead.drawing() &&
          chatDead.phase == Phase::WaitingChat, "never draw or call while chat covers the view");
    check(frame(chatDead, 2500, deathWithChat) == Action::None && !chatDead.drawing(), "waiting chat stays invisible");
    check(frame(chatDead, 2750, dead()) == Action::None && chatDead.drawing(), "death resumes after chat closes within deadline");
    Experiment chatTimeout; arm(chatTimeout);
    frame(chatTimeout, 2250, deathWithChat); frame(chatTimeout, 2500, deathWithChat); frame(chatTimeout, 2750, deathWithChat);
    check(frame(chatTimeout, 3000, deathWithChat) == Action::Stopped && !chatTimeout.drawing() &&
          frame(chatTimeout, 3250, dead()) == Action::None && !chatTimeout.drawing(), "late chat closure falls back without retry");
    Experiment chatLoss; arm(chatLoss); frame(chatLoss, 2250, deathWithChat);
    auto otherWindow = deathWithChat; otherWindow.safe = false;
    check(frame(chatLoss, 2500, otherWindow) == Action::Stopped && !chatLoss.drawing(), "other UI guard cancels pending chat");
    Experiment chatPed; arm(chatPed); frame(chatPed, 2250, deathWithChat);
    auto changedPed = deathWithChat; changedPed.pedA++;
    check(frame(chatPed, 2500, changedPed) == Action::Stopped, "ped change cancels pending chat");
    Experiment chatSession; arm(chatSession); frame(chatSession, 2250, deathWithChat);
    auto changedSession = deathWithChat; changedSession.session++;
    check(frame(chatSession, 2500, changedSession) == Action::Stopped, "session change cancels pending chat");
    Experiment chatHazard; arm(chatHazard); frame(chatHazard, 2250, deathWithChat);
    auto chatAir = deathWithChat; chatAir.eligible = false; chatAir.settled = false;
    check(frame(chatHazard, 2500, chatAir) == Action::None && !chatHazard.drawing(),
          "transient air while chat closes never permits rendering or action");
    check(frame(chatHazard, 2750, dead()) == Action::None && chatHazard.drawing(),
          "chat closure permits rest observation after transient air");
    Experiment chatGap; arm(chatGap); frame(chatGap, 2250, deathWithChat);
    check(frame(chatGap, 2751, dead()) == Action::Stopped, "frame gap cancels pending chat");
    Experiment startChat;
    for (uint64_t n = 0; n <= 3000; n += 250) startChat.step(n, typing);
    check(startChat.phase == Phase::Ready && !startChat.drawing(), "chat permits coherent life observation, never drawing");
    Experiment chatUnsafe; arm(chatUnsafe); auto typingHidden = typing; typingHidden.safe = false;
    chatUnsafe.step(2250, typingHidden);
    check(chatUnsafe.phase == Phase::Ready && !chatUnsafe.drawing(), "covered life preserves observation without drawing");
    auto hiddenDeath = dead(); hiddenDeath.safe = false;
    check(frame(chatUnsafe, 2500, hiddenDeath) == Action::Stopped && !chatUnsafe.drawing(),
          "death under other UI falls back without drawing or mutation");
    Experiment chatAfter; arm(chatAfter); frame(chatAfter, 2250, dead());
    check(frame(chatAfter, 2500, deathWithChat) == Action::Stopped && !chatAfter.drawing(),
          "chat opening while the panel is visible cancels");
    auto moving = dead(); moving.settled = false;
    check(frame(e, 2250, moving) == Action::None && e.drawing() && e.phase == Phase::Screen,
          "first coherent death draws even while not settled");
    for (uint64_t n = 2500; n <= 3250; n += 250) frame(e, n, moving);
    check(e.drawing() && !e.confirmed, "moving ground can show screen without allowing call");
    for (uint64_t n = 3500; n <= 7500; n += 250)
        check(frame(e, n, dead()) == Action::None, "no call before full stable-ground interval");
    check(frame(e, 7750, dead()) == Action::None, "500 ms plus four seconds not yet reached");
    check(frame(e, 8000, dead()) == Action::Resurrect && e.phase == Phase::Watching,
          "one call after four seconds displayed and full stable-ground interval");
    check(frame(e, 8250, dead()) == Action::None && e.drawing(), "no second call while dead");
    check(frame(e, 8500, live()) == Action::None && !e.drawing() && e.phase == Phase::Watching,
          "first coherent live sample hides screen but continues observation");
    check(frame(e, 8750, dead()) == Action::None && !e.drawing(), "life blip cannot show screen again");
    for (uint64_t n = 9000; n <= 10000; n += 250) frame(e, n, live());
    check(e.phase == Phase::Locked, "one second live completes observation without claiming control");
    arm(e, 10250);
    check(runDeath(e, 12500) == Action::Resurrect, "stable life and a second death allow one new call");

    Experiment lateGround; arm(lateGround);
    for (uint64_t n = 2250; n <= 6250; n += 250) frame(lateGround, n, moving);
    for (uint64_t n = 6500; n <= 10750; n += 250)
        check(frame(lateGround, n, dead()) == Action::None, "early screen does not shorten ground safety interval");
    check(frame(lateGround, 11000, dead()) == Action::Resurrect, "late stable ground keeps the original interval");

    Experiment noFrame; arm(noFrame); noFrame.step(2250, dead());
    for (uint64_t n = 2500; n <= 4250; n += 250) noFrame.step(n, dead());
    check(noFrame.phase == Phase::Locked, "missing submission has a bounded deadline");
    Experiment stale; arm(stale); frame(stale, 2250, dead());
    stale.step(2500, dead()); stale.step(2750, dead());
    check(stale.step(3000, dead()) == Action::Stopped, "interrupted draw submission cancels");

    Experiment unsettled; arm(unsettled);
    for (uint64_t n = 2250; n < 10250; n += 250) frame(unsettled, n, moving);
    check(unsettled.drawing() && frame(unsettled, 10250, moving) == Action::Stopped && !unsettled.drawing(),
          "unsettled death falls back after eight seconds");
    check(frame(unsettled, 10500, dead()) == Action::None, "same death cannot retry");
    Experiment hazard; arm(hazard);
    auto air = dead(); air.eligible = false; air.settled = false;
    auto permanent = air; permanent.permanent = true;
    check(frame(hazard, 2250, permanent) == Action::None && hazard.drawing(), "permanent hazard can show refusal panel");
    for (uint64_t n = 2500; n < 10250; n += 250)
        check(frame(hazard, n, dead()) != Action::Resurrect, "observed hazard forbids this death's call");
    check(frame(hazard, 10250, dead()) == Action::Stopped, "unsafe death ends without mutation");
    for (auto state : {classifyEnvironment(true, true, false, false, false, 0.f, 0.f),
                       classifyEnvironment(false, true, true, false, false, 0.f, 0.f),
                       classifyEnvironment(false, false, false, false, false, nan, 0.f)}) {
        Experiment rejected; arm(rejected); frame(rejected, 2250, environmentSample(state));
        for (uint64_t n = 2500; n < 10250; n += 250)
            check(frame(rejected, n, dead()) != Action::Resurrect && rejected.disqualified,
                  "transient vehicle water or invalid reading stays disqualifying after it clears");
        check(frame(rejected, 10250, dead()) == Action::Stopped, "permanent hazard has bounded fallback");
    }
    Experiment falling; arm(falling);
    auto fallingSample = environmentSample(classifyEnvironment(false, false, false, true, false, 0.f, 0.f));
    for (uint64_t n = 2250; n < 10250; n += 250)
        check(frame(falling, n, fallingSample) != Action::Resurrect, "persistent falling cannot call");
    check(frame(falling, 10250, fallingSample) == Action::Stopped, "persistent falling times out");
    Experiment persistentAir; arm(persistentAir);
    for (uint64_t n = 2250; n < 10250; n += 250)
        check(frame(persistentAir, n, air) != Action::Resurrect, "persistent air cannot call");
    check(frame(persistentAir, 10250, air) == Action::Stopped, "persistent air times out");
    Experiment fastGround; arm(fastGround);
    auto tooFast = environmentSample(classifyEnvironment(false, false, false, false, false, 0.51f, 0.f));
    for (uint64_t n = 2250; n < 10250; n += 250) frame(fastGround, n, tooFast);
    check(frame(fastGround, 10250, tooFast) == Action::Stopped, "low height with excessive speed times out");
    Experiment bounce; arm(bounce);
    for (uint64_t n = 2250; n <= 3000; n += 250) frame(bounce, n, dead());
    check(frame(bounce, 3250, air) == Action::None && !bounce.confirmed, "air rebound clears ground confirmation");
    for (uint64_t n = 3500; n < 8000; n += 250)
        check(frame(bounce, n, dead()) != Action::Resurrect, "rebound restarts all 4.5 seconds of rest");
    check(frame(bounce, 8000, dead()) == Action::Resurrect, "settled rebound can make one later call");
    Experiment lateBounce; arm(lateBounce);
    for (uint64_t n = 2250; n < 9500; n += 250) frame(lateBounce, n, moving);
    frame(lateBounce, 9500, dead()); frame(lateBounce, 9750, dead()); frame(lateBounce, 10000, dead());
    check(lateBounce.confirmed && frame(lateBounce, 10250, air) == Action::Stopped,
          "late rebound cannot extend the eight-second ground confirmation deadline");
    Experiment lateConfirmation; arm(lateConfirmation);
    for (uint64_t n = 2250; n <= 9750; n += 250) frame(lateConfirmation, n, moving);
    frame(lateConfirmation, 9900, dead()); frame(lateConfirmation, 10150, dead());
    check(frame(lateConfirmation, 10400, dead()) == Action::Stopped,
          "confirmation first reached after deadline cannot rescue the attempt");

    Experiment window; arm(window); frame(window, 2250, dead());
    auto hidden = dead(); hidden.safe = false;
    check(frame(window, 2500, hidden) == Action::Stopped && !window.drawing(), "window or UI loss closes screen");
    Experiment loading; arm(loading); frame(loading, 2250, dead());
    auto absent = dead(); absent.available = false;
    check(frame(loading, 2500, absent) == Action::Stopped, "loading or disconnect cancels");
    Experiment changed; arm(changed); frame(changed, 2250, dead());
    auto other = dead(); other.pedA++;
    check(frame(changed, 2500, other) == Action::Stopped, "ped change cancels");
    Experiment session; arm(session); frame(session, 2250, dead());
    auto otherSession = dead(); otherSession.session++;
    check(frame(session, 2500, otherSession) == Action::Stopped, "session change cancels");
    Experiment gap; arm(gap); frame(gap, 2250, dead());
    check(frame(gap, 2751, dead()) == Action::Stopped, "frame gap cancels");
    Experiment toggle; arm(toggle); frame(toggle, 2250, dead()); disabled = dead(); disabled.enabled = false;
    check(frame(toggle, 2500, disabled) == Action::Stopped, "disable cancels");
    Experiment shifts; arm(shifts);
    frame(shifts, 2250, dead()); frame(shifts, 2500, dead()); frame(shifts, 2750, dead());
    check(frame(shifts, 3000, moving) == Action::None && !shifts.confirmed,
          "movement after settled confirmation resets rest rather than allowing a call");

    Experiment fail; arm(fail);
    check(runDeath(fail, 2250) == Action::Resurrect, "attempt starts observation");
    for (uint64_t n = 7000; n <= 16750; n += 250) frame(fail, n, dead());
    check(fail.phase == Phase::Locked && frame(fail, 17000, dead()) == Action::None, "timeout closes UI without retry");
    Experiment incoherent; arm(incoherent); runDeath(incoherent, 2250);
    auto invalid = live(); invalid.live = false;
    check(frame(incoherent, 7000, invalid) == Action::Stopped &&
          frame(incoherent, 7250, dead()) == Action::None, "incoherent recovery stops without retry");
    return failures ? 1 : 0;
}
