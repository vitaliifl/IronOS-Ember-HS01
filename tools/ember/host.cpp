// Runs the real EmberCore.cpp on a computer: scripted buttons, a crude tip model, faults.
//   tools/ember/run.sh  ->  pass/fail list and tools/ember/out/*.pbm screens
#include "EmberCore.hpp"
#include <cstdio>
#include <cstring>
#include <string>
using namespace Ember;
using M = Mode;

static uint32_t now = 0, movedAtMs = 0;
static double   tip = 25, watts = 0;
static bool     L = false, R = false, out = false, dead = false, stuck = false, hand = false, on = true, runawayFlag = false;
static uint16_t volts = 200, goal = 0, pd = 0, v[oCount], saved[oCount];
static const char *const languages[] = {"uk", "en", "ru"};
static int      saves = 0, fails = 0, lang = 0;

static void defaults() {
  memset(v, 0, sizeof(v));
  v[oTarget] = 320; v[oBoost] = 420; v[oSleepTemp] = 150; v[oStep] = 1; v[oBright] = 2;
  v[oSag] = 1; v[oP1] = 300; v[oP2] = 330; v[oP3] = 360; v[oSleepMin] = 5; v[oOffMin] = 10; v[oBoostSec] = 60; v[oPd] = 3;
  for (int t = 0; t < 4; t++) for (int i = 0; i < 3; i++) v[oCal + t * 3 + i] = 150 + i * 100;
}
uint32_t Port::ms() { return now; }
bool     Port::leftDown() { return L; }
bool     Port::rightDown() { return R; }
uint16_t Port::tipC() { return out ? 900 : (uint16_t)tip; }
bool     Port::tipOut() { return out; }
uint16_t Port::voltsX10() { return volts; }
uint16_t Port::wattsX10() { return (uint16_t)(watts * 10); }
uint32_t Port::movedAt() { return movedAtMs; }
bool     Port::runaway() { const bool f = runawayFlag; runawayFlag = false; return f; }
void     Port::target(uint16_t c) { goal = c; }
void     Port::requestPd(uint8_t x) { pd = x; }
void     Port::show(const uint8_t *, bool h, uint8_t, bool o) { hand = h; on = o; }
uint16_t Port::get(uint8_t o) { return v[o]; }
void     Port::set(uint8_t o, uint16_t x) { v[o] = x; }
void     Port::save() { saves++; memcpy(saved, v, sizeof(v)); }
bool     Port::factoryReset() { defaults(); return true; }

static void step(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 40) {
    now += 40;
    double p = goal && !out ? (goal - tip) * 3 : 0;
    watts    = p < 0 ? 0 : p > 60 ? 60 : p;
    if (stuck) tip += 3;
    tip += (dead ? 0 : watts * 0.06) - (tip - 25) * 0.004; // a dead heater still gets commanded power
    frame();
  }
}
static void tap(bool l, bool r) { L = l; R = r; step(120); L = R = false; step(120); }
static void left() { tap(true, false); }
static void rgt() { tap(false, true); }
static void holdL() { L = true; step(640); L = false; step(120); }
static void holdR() { R = true; step(640); R = false; step(120); }
static void both() { tap(true, true); }
static void check(const char *what, bool ok) { if (!ok) fails++; printf("%s %s\n", ok ? "  ok  " : "FAIL  ", what); }
static void shot(const char *name) {
  step(40);
  std::string p = "tools/ember/out/" + std::string(languages[lang]) + "_" + name + ".pbm";
  FILE       *f = fopen(p.c_str(), "w");
  fprintf(f, "P1\n128 32\n");
  for (int y = 0; y < 32; y++) { for (int x = 0; x < 128; x++) fputc(fb[x + y / 8 * 128] >> (y & 7) & 1 ? '0' : '1', f); fputc('\n', f); }
  fclose(f);
}
static void boot(bool first) { out = dead = stuck = runawayFlag = L = R = false; tip = 25; volts = 200; goal = 0; movedAtMs = 0; start(first); step(1600); }
// from Ready: open category c, item i
static void open(int c, int i) { holdL(); while (c--) rgt(); holdR(); while (i--) rgt(); holdR(); }
static void home() { for (int i = 0; i < 4 && mode() != M::Standby; i++) holdL(); }

int main() {
  for (lang = 0; lang < 3; lang++) {
    defaults(); now = 1000; saves = 0;
    printf("--- %s\n", languages[lang]);
    boot(true);
    check("first start asks the language", mode() == M::Edit && v[oTarget] == 300 && v[oStep] == 5);
    for (int i = 0; i < lang; i++) rgt();
    check("select language", v[oLang] == lang);
    shot("language"); holdR(); home();
    check("language saved", saved[oLang] == lang);
    check("ready, heater off", mode() == M::Standby && goal == 0);
    shot("ready"); tip = 309; step(400); shot("cooling"); tip = 25; step(400);
    rgt(); check("short right: +5", v[oTarget] == 305); left(); check("short left: -5", v[oTarget] == 300);
    both(); check("both: next preset", v[oTarget] == 330 && v[oPreset] == 1); both(); both();
    holdR(); check("hold right: heat", mode() == M::Work && goal == 300);
    step(2000); shot("heating"); step(20000); check("reaches the target", tip > 290 && tip < 305); shot("solder");
    R = true; step(1000); check("boost while held", mode() == M::Boost && goal == 420); shot("boost");
    step(3000); check("still boosting", mode() == M::Boost);
    R = false; step(80); check("release ends boost", mode() == M::Work && goal == 300);
    v[oBoostSec] = 10; R = true; step(12000); check("boost time limit while held", mode() == M::Work && goal == 300);
    R = false; step(200); v[oBoostSec] = 60;
    v[oView] = 1; step(20000); shot("graph"); v[oView] = 0;
    movedAtMs = now; step(5 * 60000 + 2000); check("sleeps without movement", mode() == M::Sleep && goal == 150); shot("sleep");
    movedAtMs = now + 40; step(200); check("movement wakes", mode() == M::Work);
    step(5 * 60000 + 2000); left(); check("a button wakes, target unchanged", mode() == M::Work && v[oTarget] == 300);
    step(16 * 60000); check("turns off after sleep", mode() == M::Standby && goal == 0);
    step(20 * 60000); check("screen off when cold and idle", !on);
    left(); check("first press only wakes the screen", on && v[oTarget] == 300);
    holdR(); step(8000); holdL(); check("hold left: stop", mode() == M::Standby && goal == 0);

    tip = 25; out = true; step(400); check("no tip", mode() == M::NoTip && goal == 0); shot("notip");
    runawayFlag = true; step(200); out = false; step(200); check("tip back: ready, no false fault", mode() == M::Standby);
    holdR(); step(5000); out = true; step(400); check("tip pulled while heating", mode() == M::NoTip && goal == 0); out = false; tip = 25; step(400);
    dead = true; holdR(); step(10000); check("not heating", mode() == M::NoHeat && goal == 0); shot("noheat"); left(); dead = false; check("press: back to ready", mode() == M::Standby);
    holdR(); step(1000); runawayFlag = true; step(80); check("IronOS runaway", mode() == M::NoHeat); left();
    volts = 50; step(400); holdR(); step(400); check("low voltage", mode() == M::LowV && goal == 0); shot("lowv"); left(); volts = 200; step(200);
    volts = 240; step(400); check("high voltage", mode() == M::HighV && goal == 0); shot("highv"); volts = 200; step(400); check("voltage back", mode() == M::Standby);
    holdR(); for (int i = 0; i < 40; i++) { tip = 490; step(40); } check("overheat latches", mode() == M::Over && goal == 0); shot("over");
    boot(false); step(4000); stuck = true; step(5000); check("stuck heater while off", mode() == M::Stuck && pd == 9); shot("stuck");
    boot(false); step(4000); out = true; step(400); out = false; tip = 320; step(8000); check("hot tip put in is not 'stuck'", mode() != M::Stuck);

    boot(false);
    holdL(); check("hold left: menu", mode() == M::Menu); shot("menu"); holdR(); shot("menu_solder"); for (int i = 0; i < 4; i++) rgt(); shot("menu_boostlimit"); home();
    open(0, 0); check("edit preset 1", mode() == M::Edit); rgt(); shot("edit"); holdR(); check("saved", v[oP1] == 305 && mode() == M::Menu); home();
    open(0, 0); rgt(); holdL(); check("cancel restores", v[oP1] == 305); home();
    open(1, 0); shot("pd"); left(); holdR(); check("PD 15 V requested", pd == 15); home();
    open(0, 7); check("calibration", mode() == M::Calib && goal == 150); step(8000); shot("calib");
    for (int p = 0; p < 3; p++) { for (int i = 0; i < 10; i++) rgt(); holdR(); }
    check("three points stored", mode() == M::CalDone && v[oCal] == 160 && v[oCal + 1] == 260 && v[oCal + 2] == 360); shot("caldone");
    check("correction applied", correctTempCx10(2000) == 2100 && correctTempCx10(250) == 250);
    home();
    open(3, 0); left(); check("previous language", v[oLang] == (lang + 2) % 3);
    holdL(); check("cancel restores language", v[oLang] == lang); home();
    open(3, 3); check("brightness", mode() == M::Edit); shot("bright"); holdL(); home();
    open(3, 5); check("statistics", mode() == M::Stats); shot("stats"); home();
    open(3, 6); check("service, cold", mode() == M::Service && goal == 0); holdR(); check("service heats", goal == v[oTarget]); shot("service"); holdL(); check("leaving stops", goal == 0); home();
    open(3, 8); shot("about"); home();
    open(1, 1); shot("limit"); home();
    v[oLeftHand] = 1; step(200); L = true; step(640); L = false; step(120); check("left hand: buttons swapped", mode() == M::Work && hand); v[oLeftHand] = 0; boot(false);
    holdL(); step(61000); check("menu times out", mode() == M::Standby);
    boot(false);
    check("weak charger: limit drops", sagLimit(600, 1, 200, 160) == 510 && sagLimit(600, 2, 200, 160) == 433);
    check("same frame counted once", sagLimit(600, 2, 200, 160) == 433);
    check("recovers", sagLimit(600, 3, 200, 195) == 443 && sagLimit(600, 40, 200, 195) == 453);
    v[oSag] = 0; check("off in settings", sagLimit(600, 41, 200, 100) == 600); v[oSag] = 1;
    check("floor 10 W", [] { int32_t r = 0; for (int i = 50; i < 90; i++) r = sagLimit(600, i, 200, 100); return r == 100; }());
    holdR(); step(3000); shot("sag_a"); step(1000); shot("sag_b"); sagLimit(600, 200, 200, 200); v[oSag] = 0; sagLimit(600, 201, 200, 200); v[oSag] = 1;
    v[oAuto] = 1; boot(false); check("auto heat on power-up", mode() == M::Work && goal == v[oTarget]);
    out = true; tip = 25; start(false); step(2400); check("auto heat without a tip", mode() == M::NoTip && goal == 0); out = false; step(400); check("then ready, not heating", mode() == M::Standby && goal == 0);
    v[oAuto] = 0; boot(false); check("no auto heat by default", mode() == M::Standby && goal == 0);
    open(0, 8); rgt(); check("auto heat toggles", v[oAuto] == 1); shot("auto"); holdL(); check("cancel", v[oAuto] == 0); home();
    open(1, 2); shot("sag_menu"); holdL(); home();
    check("alive", heaterAllowed()); now += 3000; check("frozen interface cuts the heater", !heaterAllowed());
    step(40);
    open(3, 7); rgt(); holdR(); check("factory reset", v[oP1] == 300);
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
