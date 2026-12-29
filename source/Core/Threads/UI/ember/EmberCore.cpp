#include "configuration.h"
#ifdef EMBER_UI
#include "EmberCore.hpp"
#include "EmberFont.hpp"
#include <string.h>

namespace Ember {
uint8_t fb[128 * 4];

// ---- state -------------------------------------------------------------------------------
enum Item : uint8_t { P1, P2, P3, BOOST, BMAX, STEP, TIP, CALIB, AUTO, VOLT, LIMIT, SAG, SLEEPMIN, OFFMIN, SLEEPT, LANG, HAND, UNIT, BRIGHT, VIEW, STATS, SERVICE, RESET, ABOUT };
static const Item    CATS[4][9] = {{P1, P2, P3, BOOST, BMAX, STEP, TIP, CALIB, AUTO}, {VOLT, LIMIT, SAG}, {SLEEPMIN, OFFMIN, SLEEPT}, {LANG, HAND, UNIT, BRIGHT, VIEW, STATS, SERVICE, RESET, ABOUT}};
static const uint8_t CAT_LEN[4] = {9, 3, 3, 9};
static const uint8_t PDV[4]     = {9, 12, 15, 20};
static const uint16_t MAX_C = 420, HOLD_MS = 500;

static Mode              cur = Mode::Boot;
static uint32_t          modeSince, buttonAt, lastFrame, heatCheckAt, sessionMs, sessionCWh;
static int8_t            cat = -1; // -1: root of the menu
static uint8_t           sel, calStep;
static Item              key;
static uint16_t          temp = 25, tipAvg, meas, watts, volts, heatCheckTemp, oldValue;
static bool              firstRun, yes, ready, serviceHot, screenOn = true, sleepArmed;
static volatile bool     rawTemperature;
static uint8_t           noTip, lowV, highV, over;
static volatile bool     sagging;

static uint16_t get(uint8_t o) { return Port::get(o); }
static void     set(uint8_t o, uint16_t v) { Port::set(o, v); }
static const char *T(const char *uk, const char *en, const char *ru) {
  const uint16_t lang = get(oLang);
  return lang == 2 ? ru : lang == 1 ? en : uk;
}

Mode mode() { return cur; }
bool heaterAllowed() { return Port::ms() - lastFrame < 2000; }

static bool usesPower(Mode m) { return m == Mode::Work || m == Mode::Boost || m == Mode::Sleep || m == Mode::Calib || (m == Mode::Service && serviceHot); }
static void go(Mode m) {
  cur            = m;
  modeSince      = Port::ms();
  rawTemperature = m == Mode::Calib;
  if (m != Mode::Service) {
    serviceHot = false;
  }
  if (m == Mode::Work || m == Mode::Boost) {
    heatCheckAt   = modeSince + 8000;
    heatCheckTemp = temp;
  }
  if (m == Mode::Standby) {
    ready = false;
  }
}

static uint16_t limitW() {
  const uint16_t l = get(oLimit);
  return l && l < 65 ? l : 65;
}
static uint16_t activeTarget() {
  const uint16_t t = get(oTarget), sl = get(oSleepTemp);
  return cur == Mode::Boost ? get(oBoost) : cur == Mode::Sleep ? (sl < t ? sl : t) : cur == Mode::Calib ? 150 + calStep * 100 : t;
}

// Points: what the iron believed (150, 250, 350) against what the thermometer showed.
int32_t correctTempCx10(int32_t t) {
  if (rawTemperature) {
    return t;
  }
  const uint8_t tip = get(oTip);
  int32_t       x0 = 250, y0 = 250;
  for (uint8_t i = 0; i < 3; i++) {
    const int32_t x1 = 1500 + i * 1000;
    int32_t       y1 = (int32_t)get(oCal + tip * 3 + i) * 10;
    if (y1 < y0 + 200) {
      y1 = y0 + 200; // never let a bad point turn the curve over
    }
    if (t <= x1 || i == 2) {
      return y0 + (t - x0) * (y1 - y0) / (x1 - x0);
    }
    x0 = x1;
    y0 = y1;
  }
  return t;
}

// ---- menu values -------------------------------------------------------------------------
struct Range {
  uint8_t  opt;
  uint16_t min, max, step;
};
static Range range(Item k) {
  switch (k) {
  case P1:
  case P2:
  case P3:
    return {(uint8_t)(oP1 + (k - P1)), 100, MAX_C, 5};
  case BOOST:
    return {oBoost, 250, MAX_C, 5};
  case BMAX:
    return {oBoostSec, 10, 120, 5};
  case STEP:
    return {oStep, 1, 50, 1};
  case TIP:
    return {oTip, 0, 3, 1};
  case VOLT:
    return {oPd, 0, 3, 1};
  case LIMIT:
    return {oLimit, 10, 65, 5};
  case AUTO:
    return {oAuto, 0, 1, 1};
  case SAG:
    return {oSag, 0, 1, 1};
  case SLEEPMIN:
    return {oSleepMin, 0, 60, 1};
  case OFFMIN:
    return {oOffMin, 0, 60, 1};
  case SLEEPT:
    return {oSleepTemp, 100, 200, 10};
  case LANG:
    return {oLang, 0, 2, 1};
  case HAND:
    return {oLeftHand, 0, 1, 1};
  case UNIT:
    return {oFahrenheit, 0, 1, 1};
  case BRIGHT:
    return {oBright, 1, 5, 1};
  default:
    return {oView, 0, 1, 1};
  }
}
static void change(int d) {
  const Range r = range(key);
  int32_t     v = get(r.opt) + d * r.step;
  if (key == LANG) {
    v = v < r.min ? r.max : v > r.max ? r.min : v;
  } else if (r.max == 1) {
    v = !get(r.opt);
  }
  set(r.opt, v < r.min ? r.min : v > r.max ? r.max : v);
}

// ---- text --------------------------------------------------------------------------------
struct Str {
  char    c[40];
  uint8_t n = 0;
  Str() { c[0] = 0; }
  Str &add(const char *s) {
    while (*s && n < sizeof(c) - 1) {
      c[n++] = *s++;
    }
    c[n] = 0;
    return *this;
  }
  Str &num(uint32_t v, uint8_t digits = 1) {
    char    b[11];
    uint8_t i = 10;
    b[10]     = 0;
    do {
      b[--i] = '0' + v % 10;
      v /= 10;
    } while (v || 10 - i < digits);
    return add(b + i);
  }
};
static uint16_t toUnit(uint16_t c) { return get(oFahrenheit) ? (c * 9 + 2) / 5 + 32 : c; }
static Str      deg(uint16_t c) { return Str().num(toUnit(c)).add("°"); }
static Str      whStr(uint32_t cwh) { return Str().num(cwh / 100).add(".").num(cwh / 10 % 10).add(T(" Вт·г", " Wh", " Вт·ч")); }
static Str      voltStr() { return Str().num(volts / 10).add(".").num(volts % 10).add(T("В", "V", "В")); }

static const char *itemName(Item k) {
  static const char *const uk[] = {"Пресет 1", "Пресет 2", "Пресет 3", "Буст", "Ліміт бусту", "Крок", "Жало", "Калібрування", "Автостарт", "Напруга PD", "Ліміт", "Слабк. блок", "Заснути", "Вимкнути", "Темп. сну", "Мова", "Рука", "Одиниці", "Яскравість", "Екран", "Статистика", "Сервіс", "Скинути все", "Про паяльник"};
  static const char *const en[] = {"Preset 1", "Preset 2", "Preset 3", "Boost", "Boost limit", "Step", "Tip", "Calibration", "Auto heat", "PD voltage", "Power limit", "Weak PSU", "Sleep after", "Turn off", "Sleep temp", "Language", "Hand", "Units", "Brightness", "Screen", "Statistics", "Service", "Reset all", "About"};
  static const char *const ru[] = {"Пресет 1", "Пресет 2", "Пресет 3", "Буст", "Время буста", "Шаг", "Жало", "Калибровка", "Автонагрев", "Напряж. PD", "Макс. мощн.", "Слабый БП", "Сон через", "Выкл. через", "Темп. сна", "Язык", "Рука", "Единицы", "Яркость", "Экран", "Статистика", "Сервис", "Сбросить всё", "О паяльнике"};
  return T(uk[k], en[k], ru[k]);
}
static const char *catName(uint8_t c) {
  return c == 0 ? T("Паяння", "Soldering", "Пайка") : c == 1 ? T("Живлення", "Power", "Питание") : c == 2 ? T("Сон", "Sleep", "Сон") : T("Система", "System", "Система");
}
static Str value(Item k) {
  if (k == CALIB || k >= STATS) {
    return Str();
  }
  const uint16_t v = get(range(k).opt);
  switch (k) {
  case P1:
  case P2:
  case P3:
  case BOOST:
  case SLEEPT:
    return deg(v);
  case BMAX:
    return Str().num(v).add(T(" с", " s", " с"));
  case STEP:
    return Str().num(v).add("°");
  case AUTO:
  case SAG:
    return Str().add(v ? T("увімк", "on", "вкл") : T("вимк", "off", "выкл"));
  case TIP:
    return Str().num(v + 1);
  case VOLT:
    return Str().num(PDV[v & 3]).add(T(" В", " V", " В"));
  case LIMIT:
    return Str().num(limitW()).add(T(" Вт", " W", " Вт"));
  case SLEEPMIN:
  case OFFMIN:
    return v ? Str().num(v).add(T(" хв", " min", " мин")) : Str().add(T("вимк", "off", "выкл"));
  case LANG:
    return Str().add(T("УКР", "ENG", "РУС"));
  case HAND:
    return Str().add(v ? T("ліва", "left", "левая") : T("права", "right", "правая"));
  case UNIT:
    return Str().add(v ? "°F" : "°C");
  case VIEW:
    return Str().add(v ? T("графік", "graph", "график") : T("звичайний", "normal", "обычный"));
  default:
    return Str().num(v);
  }
}

// ---- drawing -----------------------------------------------------------------------------
static void px(int x, int y, bool v) {
  if (x >= 0 && x < 128 && y >= 0 && y < 32) {
    if (v) {
      fb[x + (y / 8) * 128] |= 1 << (y & 7);
    } else {
      fb[x + (y / 8) * 128] &= ~(1 << (y & 7));
    }
  }
}
static void rect(int x, int y, int w, int h, bool v = true) {
  for (int j = 0; j < h; j++) {
    for (int i = 0; i < w; i++) {
      px(x + i, y + j, v);
    }
  }
}
static uint16_t next(const char *&s) { // UTF-8, enough for two-byte characters
  const uint8_t a = *s++;
  return a < 0x80 ? a : (uint16_t)((a & 0x1F) << 6 | (*s++ & 0x3F));
}
static int length(const char *s) {
  int n = 0;
  while (*s) {
    next(s);
    n++;
  }
  return n;
}
static uint8_t glyph(uint16_t code) {
  for (uint8_t i = 0; i < GLYPHS; i++) {
    if (glyphCode[i] == code) {
      return i;
    }
  }
  return 0;
}
static int text(const char *s, int x, int y, bool ink = true) {
  while (*s) {
    const uint8_t *g = font6x8[glyph(next(s))];
    for (int i = 0; i < 6; i++) {
      for (int j = 0; j < 8; j++) {
        if (g[i] >> j & 1) {
          px(x + i, y + j, ink);
        }
      }
    }
    x += 6;
  }
  return x;
}
static void right(const char *s, int y, bool ink = true, int x = 128) { text(s, x - length(s) * 6, y, ink); }
// Fixed-width cells have uneven side bearings. Use the actual lit columns
// for centring, and the occupied rows to fit accents and descenders.
static int centeredX(const char *s, int w, int mid = 64, uint16_t *rows = nullptr) {
  int left = -1, end = 0, x = 0;
  while (*s) {
    const uint8_t id = glyph(next(s));
    for (int i = 0; i < w; i++) {
      const int      col  = (i * 12 + 6) / w;
      const uint16_t bits = w == 6 ? font6x8[id][i] : font12x16[id][col] | (font12x16[id][col + 12] << 8);
      if (bits) {
        if (left < 0) {
          left = x + i;
        }
        end = x + i + 1;
        if (rows) {
          *rows |= bits;
        }
      }
    }
    x += w;
  }
  return mid - (left + end + 1) / 2;
}
static void statsRow(uint32_t seconds, uint32_t cwh, int y) {
  const Str energy = whStr(cwh);
  Str time;
  time.num(seconds / 3600).add(":").num(seconds / 60 % 60, 2);
  // Keep hours and minutes when the two lifetime counters fill the row.
  if ((time.n + 3 + length(energy.c)) * 6 <= 128) {
    time.add(":").num(seconds % 60, 2);
  }
  text(time.c, 0, y);
  right(energy.c, y);
}
static void center(const char *s, int y) { text(s, centeredX(s, 6), y); }
// The 12x16 font stretched to w x h per character
static void big(const char *s, int x, int y, int h = 16, bool ink = true, int w = 12) {
  while (*s) {
    const uint8_t *g = font12x16[glyph(next(s))];
    for (int i = 0; i < w; i++) {
      const int gi = (i * 12 + 6) / w;
      for (int j = 0; j < h; j++) {
        const int gj = (j * 16 + 8) / h;
        if ((gj < 8 ? g[gi] >> gj : g[12 + gi] >> (gj - 8)) & 1) {
          px(x + i, y + j, ink);
        }
      }
    }
    x += w;
  }
}
static void centeredBig(const char *s, int top, int height, int w = 12) {
  uint16_t  rows = 0;
  const int x    = centeredX(s, w, 64, &rows);
  if (!rows) {
    return;
  }
  const int first = __builtin_ctz(rows), bottom = 32 - __builtin_clz(rows);
  const int inkHeight = bottom - first;
  if (inkHeight <= height) {
    big(s, x, top + (height - inkHeight) / 2 - first, 16, true, w);
  } else {
    big(s, x, top, 16 - (bottom - height), true, w);
  }
}
static int title(const char *a, const char *b = "") {
  text(a, 0, 0);
  right(b, 0);
  // Some letters use the eighth row of the small font.
  int line = 8;
  for (int x = 0; x < 128; x++) {
    if (fb[x] & 0x80) {
      line = 9;
      break;
    }
  }
  rect(0, line, 128, 1);
  return line + 2;
}
static void message(const char *a, const char *b, const char *c) {
  center(a, 2);
  center(b, 13);
  center(c, 24);
}

static const uint8_t HIST = 128;
static uint16_t      histT[HIST];
static uint8_t       histW[HIST];
static uint8_t       histAt;

static const char *modeName() {
  switch (cur) {
  case Mode::Boost:
    return T("БУСТ", "BOOST", "БУСТ");
  case Mode::Sleep:
    return T("Сон", "Sleep", "Сон");
  case Mode::Standby:
    return temp >= 50 ? T("Остигає", "Cooling", "Охлаждение") : T("Готовий", "Ready", "Готов");
  default:
    return temp + 6 < activeTarget() ? T("Нагрів", "Heating", "Нагрев") : T("Паяння", "Solder", "Пайка");
  }
}
static void drawGraph() {
  const uint16_t goal = activeTarget();
  const int      x    = text(deg(temp).c, 0, 0);
  text("/", x, 0);
  text(deg(goal).c, x + 6, 0);
  right(Str().num(watts).add(T("Вт", "W", "Вт")).c, 0);
  int lo = temp < goal ? temp : goal, hi = temp > goal ? temp : goal;
  for (uint8_t i = 0; i < HIST; i++) {
    if (histT[i]) {
      lo = histT[i] < lo ? histT[i] : lo;
      hi = histT[i] > hi ? histT[i] : hi;
    }
  }
  hi += 10;
  lo = lo > 10 ? lo - 10 : 0;
  auto at = [&](int t) { return 31 - (t - lo) * 22 / (hi - lo); };
  for (uint8_t i = 0; i < HIST; i++) {
    const uint8_t k = (histAt + i) % HIST;
    const int     h = histW[k] * 12 / 65;
    for (int j = i & 1; j < h; j += 2) {
      px(i, 31 - j, true);
    }
    if (histT[k]) {
      px(i, at(histT[k]), true);
    }
    if (!(i & 3)) {
      px(i, at(goal), true);
    }
  }
}
// Temperature over a power bar on the left, state in the middle, presets in the right column
static void drawMain() {
  const bool boost = cur == Mode::Boost;
  if (get(oView) && (cur == Mode::Work || boost)) {
    return drawGraph();
  }
  const Str tt = deg(temp);
  const int digits = length(tt.c), width = digits > 4 ? 9 : 12;
  big(tt.c, 48 - digits * width, 2, 23, true, width);
  int w = watts * 44 / limitW();
  w     = w > 44 ? 44 : w;
  rect(0, 25, 48, 7);
  rect(1, 26, 46, 5, false);
  rect(2, 27, w, 3);

  const int x = 51;
  const bool hot = boost || (cur == Mode::Standby && temp >= 50 && Port::ms() / 500 % 2 == 0);
  if (hot) {
    rect(x - 1, 0, 67, 10);
  }
  text(modeName(), x, 1, !hot);
  text(Str().add(cur == Mode::Sleep ? T("тримає ", "hold ", "цель ") : T("ціль ", "set ", "цель ")).add(deg(activeTarget()).c).c, x, 12);
  if (cur == Mode::Standby) {
    text(voltStr().c, x, 23);
  } else if (cur == Mode::Sleep) {
    text(T("рух будить", "move wakes", "Подвигай"), x, 23);
  } else if (sagging && Port::ms() / 1000 % 2) {
    text(T("слабк. блок", "weak PSU", "Слабый БП"), x, 23);
  } else {
    text(Str().num((volts + 5) / 10).add(T("В ", "V ", "В ")).num(watts).add(T("Вт", "W", "Вт")).c, x, 23);
  }
  for (uint8_t i = 0; i < 3; i++) {
    const bool on = i == get(oPreset) && get(oTarget) == get(oP1 + i);
    if (on) {
      rect(119, i * 11, 9, 10);
    }
    text(Str().num(i + 1).c, 121, i * 11 + 1, !on);
  }
}

// One menu entry per screen: section and position, the name in large letters, the value under it
static void drawEntry(const char *section, const char *name, const char *detail, uint8_t n) {
  text(section, 0, 0);
  right(Str().num(sel + 1).add("/").num(n).c, 0);
  centeredBig(name, 8, 16, length(name) > 10 ? 10 : 12);
  text("<", 1, 25);
  right(">", 25);
  if (detail) {
    center(detail, 25);
  } else {
    // The direction marker follows the centred verb, outside its bounds.
    const char *hold = T("тримай", "hold", "Удерживай");
    const int   end  = text(hold, centeredX(hold, 6), 25);
    text(">", end + 4, 25);
  }
}

static void draw() {
  memset(fb, 0, sizeof(fb));
  switch (cur) {
  case Mode::Boot: {
    big("EMBER", centeredX("EMBER", 12), 5);
    const uint32_t elapsed = Port::ms() - modeSince;
    const int half = elapsed < 1500 ? (elapsed * 29 + 1499) / 1500 : 29;
    rect(64 - half, 25, half * 2, 2);
    break;
  }
  case Mode::Standby:
  case Mode::Work:
  case Mode::Boost:
  case Mode::Sleep:
    drawMain();
    break;
  case Mode::Menu:
    if (cat < 0) {
      drawEntry(T("Меню", "Menu", "Меню"), catName(sel), nullptr, 4);
    } else {
      const Item it = CATS[cat][sel];
      const Str  v  = value(it);
      drawEntry(catName(cat), itemName(it), v.n ? v.c : nullptr, CAT_LEN[cat]);
    }
    break;
  case Mode::Edit: {
    const int top = title(itemName(key));
    const Str v = value(key);
    if (length(v.c) <= 8) {
      centeredBig(v.c, top, 24 - top);
    } else {
      center(v.c, 14);
    }
    text("-", 2, 14);
    text("+", 120, 14);
    center(T("тримай > зберегти", "hold > to save", "Удерживай > сохранить"), 25);
    break;
  }
  case Mode::Calib: {
    title(T("Калібрування", "Calibration", "Калибровка"), Str().num(calStep + 1).add("/3").c);
    text(T("паяльник", "iron", "паяльник"), 0, 10);
    right(T("термометр", "meter", "термометр"), 10);
    big(deg(150 + calStep * 100).c, 0, 18);
    const Str m = deg(meas);
    big(m.c, 128 - length(m.c) * 12, 18);
    break;
  }
  case Mode::CalDone:
    message(T("Відкалібровано", "Calibrated", "Готово"), T("3 точки збережено", "3 points saved", "3 точки сохранены"), T("тримай: назад", "hold: back", "Назад: удерживай"));
    break;
  case Mode::Reset:
    title(T("Скинути все?", "Reset all?", "Сбросить всё?"));
    for (uint8_t i = 0; i < 2; i++) {
      const bool  on = yes == (i == 1);
      const char *s  = i ? T("Так", "Yes", "Да") : T("Ні", "No", "Нет");
      if (on) {
        rect(i ? 72 : 8, 12, 48, 18);
      }
      big(s, centeredX(s, 12, i ? 96 : 32), 14, 16, !on);
    }
    break;
  case Mode::Stats: {
    const uint32_t totalS = (uint32_t)get(oTotHours) * 3600 + get(oTotSec), totalC = (uint32_t)get(oTotWh) * 100 + get(oTotCWh);
    title(T("Час", "Time", "Время"), T("Енергія", "Energy", "Энергия"));
    statsRow(sessionMs / 1000, sessionCWh, 12);
    statsRow(totalS, totalC, 23);
    break;
  }
  case Mode::Service:
    // Four 7-pixel lines leave room for gutters, but not a separator.
    text(T("Сервіс", "Service", "Сервис"), 0, 0);
    right(serviceHot ? T("гріє", "heating", "нагрев") : T("тримай > гріти", "hold > heat", "Удерживай >"), 0);
    text(voltStr().c, 0, 8);
    right(Str().add(serviceHot ? "" : T("", "", "нагрев ")).num(watts).add(T(" Вт", " W", " Вт")).c, 8);
    text(Str().add(T("жало ", "tip ", "жало ")).add(deg(temp).c).c, 0, 16);
    right(Str().add(T("ціль ", "set ", "цель ")).add(deg(get(oTarget)).c).c, 16);
    text(T("датчик руху:", "motion:", "датчик движения:"), 0, 24);
    right(Port::movedAt() && Port::ms() - Port::movedAt() < 500 ? "1" : "0", 24);
    break;
  case Mode::About:
    title(T("Про паяльник", "About", "О паяльнике"));
    text("Ember 0.3 RC", 0, 12);
    right("HS-01", 12);
    text(T("Датчик руху", "Motion", "Датчик движения"), 0, 23);
    right(T("кулька", "ball", "шарик"), 23);
    break;
  case Mode::NoTip:
    message(T("Немає жала", "No tip", "Нет жала"), T("Нагрів вимкнено", "Heater off", "Нагрев отключён"), T("тримай < меню", "hold < menu", "Удерживай <: меню"));
    break;
  case Mode::LowV:
    message(T("Замала напруга", "Voltage too low", "Низкое напряжение"), voltStr().c, T("натисни: далі", "press: go on", "Нажми для возврата"));
    break;
  case Mode::HighV:
    message(T("Зависока напруга", "Voltage too high", "Высокое напряжение"), voltStr().c, T("від'єднай живлення", "unplug the power", "Отключи питание"));
    break;
  case Mode::Over:
    message(T("Перегрів", "Overheat", "Перегрев"), T("Нагрів вимкнено", "Heater off", "Нагрев отключён"), T("від'єднай живлення", "unplug the power", "Отключи питание"));
    break;
  case Mode::NoHeat:
    message(T("Не гріється", "Not heating", "Нет нагрева"), T("Перевір жало", "Check the tip", "Проверь жало"), T("натисни: далі", "press: go on", "Нажми для возврата"));
    break;
  case Mode::Stuck:
    message(T("Не вимикається!", "Heater stuck on!", "Нагрев не отключился"), T("Жало гріється саме", "Tip heats by itself", "Жало греется само"), T("ВІД'ЄДНАЙ ЖИВЛЕННЯ", "UNPLUG THE POWER", "ОТКЛЮЧИ ПИТАНИЕ"));
    break;
  default:
    break;
  }
}

// ---- actions -----------------------------------------------------------------------------
enum Key : uint8_t { kNone, kLeft, kRight, kLeftHold, kRightHold, kBoth };

static void openItem(Item k) {
  key = k;
  if (k == CALIB) {
    calStep = 0;
    meas    = 150;
    go(Mode::Calib);
  } else if (k == STATS) {
    go(Mode::Stats);
  } else if (k == SERVICE) {
    go(Mode::Service);
  } else if (k == RESET) {
    yes = false;
    go(Mode::Reset);
  } else if (k == ABOUT) {
    go(Mode::About);
  } else {
    oldValue = get(range(k).opt);
    go(Mode::Edit);
  }
}
static void backToMenu() { go(Mode::Menu); }
static void preset() {
  const uint8_t p = (get(oPreset) + 1) % 3;
  set(oPreset, p);
  set(oTarget, get(oP1 + p));
}
static void nudge(int d) {
  const int v = get(oTarget) + d * get(oStep);
  set(oTarget, v < 100 ? 100 : v > MAX_C ? MAX_C : v);
}

static void press(Key k) {
  switch (cur) {
  case Mode::Standby:
    if (k == kLeft) {
      nudge(-1);
    } else if (k == kRight) {
      nudge(1);
    } else if (k == kBoth) {
      preset();
    } else if (k == kRightHold) {
      Port::save();
      go(Mode::Work);
    } else if (k == kLeftHold) {
      cat = -1;
      sel = 0;
      go(Mode::Menu);
    }
    break;
  case Mode::Work:
    if (k == kLeft) {
      nudge(-1);
    } else if (k == kRight) {
      nudge(1);
    } else if (k == kBoth) {
      preset();
    } else if (k == kLeftHold) {
      Port::save();
      go(Mode::Standby);
    } else if (k == kRightHold) {
      go(Mode::Boost);
    }
    break;
  case Mode::Menu: {
    const uint8_t n = cat < 0 ? 4 : CAT_LEN[cat];
    if (k == kLeft) {
      sel = (sel + n - 1) % n;
    } else if (k == kRight) {
      sel = (sel + 1) % n;
    } else if (k == kRightHold) {
      if (cat < 0) {
        cat = sel;
        sel = 0;
      } else {
        openItem(CATS[cat][sel]);
      }
    } else if (k == kLeftHold && cat >= 0) {
      sel = cat;
      cat = -1;
    } else if (k == kLeftHold || k == kBoth) {
      go(Mode::Standby);
    }
    break;
  }
  case Mode::Edit:
    if (k == kLeft) {
      change(-1);
    } else if (k == kRight) {
      change(1);
    } else if (k == kRightHold) {
      if (key >= P1 && key <= P3 && get(oPreset) == key - P1) {
        set(oTarget, get(oP1 + key - P1));
      }
      if (key == VOLT) {
        Port::requestPd(PDV[get(oPd) & 3]);
      }
      Port::save();
      firstRun = false;
      backToMenu();
    } else if (k == kLeftHold) {
      set(range(key).opt, oldValue);
      firstRun = false;
      backToMenu();
    }
    break;
  case Mode::Calib:
    if (k == kLeft && meas > 150 + calStep * 100 - 60) {
      meas--;
    } else if (k == kRight && meas < 150 + calStep * 100 + 60) {
      meas++;
    } else if (k == kLeftHold) {
      backToMenu();
    } else if (k == kRightHold) {
      static uint16_t points[3];
      points[calStep] = meas;
      if (++calStep < 3) {
        meas = 150 + calStep * 100;
      } else {
        for (uint8_t i = 0; i < 3; i++) {
          set(oCal + get(oTip) * 3 + i, points[i]);
        }
        Port::save();
        go(Mode::CalDone);
      }
    }
    break;
  case Mode::Reset:
    if (k == kLeft || k == kRight) {
      yes = !yes;
    } else if (k == kRightHold && yes) {
      Port::factoryReset();
      sessionMs = sessionCWh = 0;
      start(true);
    } else if (k == kLeftHold || k == kRightHold) {
      backToMenu();
    }
    break;
  case Mode::Service:
    if (k == kRightHold) {
      serviceHot = !serviceHot;
    } else if (k == kLeftHold) {
      backToMenu();
    }
    break;
  case Mode::Stats:
  case Mode::About:
  case Mode::CalDone:
    if (k == kLeftHold || k == kRightHold) {
      backToMenu();
    }
    break;
  case Mode::NoTip:
    if (k == kLeftHold) {
      cat = -1;
      sel = 0;
      go(Mode::Menu);
    }
    break;
  case Mode::LowV:
  case Mode::NoHeat:
    go(Mode::Standby);
    break;
  default:
    break;
  }
}

static void buttons() {
  static uint32_t downAt;
  static uint8_t  seen;
  static bool     done = true; // a button held at power-on does nothing
  bool            a = Port::leftDown(), b = Port::rightDown();
  if (get(oLeftHand)) {
    const bool t = a;
    a            = b;
    b            = t;
  }
  const uint8_t  now = (a ? 1 : 0) | (b ? 2 : 0);
  const uint32_t t   = Port::ms();
  if (now) {
    buttonAt = t;
    if (!seen) {
      downAt = t;
      done   = false;
      // the first press only wakes a dark screen or a sleeping iron
      if (!screenOn) {
        done = true;
      } else if (cur == Mode::Sleep) {
        go(Mode::Work);
        done = true;
      }
    }
    seen |= now;
    if (!done && t - downAt >= HOLD_MS && (seen == 1 || seen == 2)) {
      done = true;
      press(seen == 1 ? kLeftHold : kRightHold);
    }
  } else if (seen) {
    if (!done) {
      press(seen == 1 ? kLeft : seen == 2 ? kRight : kBoth);
    }
    seen = 0;
  }
  // boost lasts only while the button is held
  if (cur == Mode::Boost && !b) {
    go(Mode::Work);
  }
}

static uint8_t count(uint8_t n, bool v) { return v ? (n < 200 ? n + 1 : 200) : 0; }

static void sense() {
  const uint16_t t   = Port::tipC();
  const bool     out = Port::tipOut();
  if (!out) {
    if (!tipAvg || t > tipAvg / 16 + 30 || t + 30 < tipAvg / 16) {
      tipAvg = t * 16; // follow big changes at once, smooth the small ones
    } else {
      tipAvg += t - (tipAvg + 8) / 16;
    }
  }
  temp  = (tipAvg + 8) / 16;
  watts = (Port::wattsX10() + 5) / 10;
  volts = Port::voltsX10();
  noTip = count(noTip, out);
  over  = count(over, !out && t > 470);
  highV = count(highV, volts > 230);
  lowV  = count(lowV, Port::ms() > 3000 && volts < 75);
}

// The heater has been off for a while and the tip still climbs by 60 degrees within two seconds
static bool heatsByItself() {
  static uint32_t offSince, refAt;
  static uint16_t ref;
  static uint8_t  frames;
  const uint32_t  now = Port::ms();
  if (usesPower(cur) || cur == Mode::Boot || noTip) {
    offSince = refAt = now;
    ref              = temp;
    frames           = 0;
    return false;
  }
  if (now - offSince < 3000) {
    refAt = now;
    ref   = temp;
    return false;
  }
  if (temp > 120 && temp > ref + 60) {
    return ++frames >= 25;
  }
  frames = 0;
  if (temp < ref || now - refAt > 2000) {
    refAt = now;
    ref   = temp;
  }
  return false;
}

static void protect() {
  const bool climbing = heatsByItself();
  const bool fault    = Port::runaway(); // read every frame: a missing tip trips it too
  if (cur == Mode::Stuck) {
    return;
  }
  if (climbing) {
    go(Mode::Stuck);
    Port::requestPd(9); // heats about five times weaker than 20 V
    return;
  }
  if (cur == Mode::Boot || cur == Mode::Over) {
    return;
  }
  if (over >= 30) { // pulling a tip out sweeps through these values for up to half a second
    return go(Mode::Over);
  }
  if (highV >= 3) {
    if (cur != Mode::HighV) {
      go(Mode::HighV);
    }
    return;
  }
  if (cur == Mode::HighV) {
    return go(Mode::Standby);
  }
  if ((cur == Mode::Menu || cur == Mode::Edit || cur == Mode::Stats || cur == Mode::About || cur == Mode::Reset)) {
    return;
  }
  if (lowV >= 5 && usesPower(cur)) {
    return go(Mode::LowV);
  }
  if (noTip >= 5 && cur != Mode::NoTip && cur != Mode::LowV) {
    return go(Mode::NoTip);
  }
  if (cur == Mode::NoTip && !noTip) {
    return go(Mode::Standby);
  }
  if (fault && !noTip && usesPower(cur)) {
    return go(Mode::NoHeat);
  }
  // Full power for eight seconds and still nearly cold: the sensor or the heater is not working
  if ((cur == Mode::Work || cur == Mode::Boost) && (int32_t)(Port::ms() - heatCheckAt) >= 0) {
    if (temp < 120 && watts >= 10 && temp < heatCheckTemp + 10) {
      return go(Mode::NoHeat);
    }
    heatCheckAt   = Port::ms() + 8000;
    heatCheckTemp = temp;
  }
}

static uint32_t idle() {
  const uint32_t now = Port::ms(), b = now - buttonAt, m = now - Port::movedAt();
  return Port::movedAt() && m < b ? m : b;
}

static void run() {
  const uint32_t now = Port::ms();
  switch (cur) {
  case Mode::Boot:
    if (now - modeSince > 1500) {
      if (firstRun) {
        cat = 3;
        sel = 0;
        openItem(LANG);
      } else {
        go(get(oAuto) ? Mode::Work : Mode::Standby);
      }
    }
    break;
  case Mode::Work:
    if (get(oSleepMin) && idle() > get(oSleepMin) * 60000u) {
      sleepArmed = true;
      go(Mode::Sleep);
    }
    break;
  case Mode::Boost:
    if (now - modeSince > get(oBoostSec) * 1000u) {
      go(Mode::Work); // the next boost needs the button to be released first
    }
    break;
  case Mode::Sleep:
    if (Port::movedAt() && (int32_t)(Port::movedAt() - modeSince) > 0) {
      go(Mode::Work);
    } else if (get(oOffMin) && now - modeSince > get(oOffMin) * 60000u) {
      Port::save();
      go(Mode::Standby);
    }
    break;
  case Mode::Calib:
    if (idle() > 600000) {
      backToMenu();
    }
    break;
  case Mode::Menu:
  case Mode::Edit:
  case Mode::Stats:
  case Mode::About:
  case Mode::Reset:
  case Mode::CalDone:
    if (now - buttonAt > 60000 && !firstRun) {
      if (cur == Mode::Edit) {
        set(range(key).opt, oldValue);
      }
      go(Mode::Standby);
    }
    break;
  default:
    break;
  }
  // the OLED goes dark after five idle minutes with a cold tip
  screenOn = !(cur == Mode::Standby && temp < 50 && idle() > 300000);
}

// Graph points, soldering time and energy
static void track(uint32_t dt) {
  static uint32_t pointMs, savedAt, part, second;
  pointMs += dt;
  if (pointMs >= 250) {
    pointMs       = 0;
    histT[histAt] = noTip ? 0 : temp ? temp : 1;
    histW[histAt] = watts > 65 ? 65 : watts;
    histAt        = (histAt + 1) % HIST;
  }
  if (!usesPower(cur)) {
    savedAt = Port::ms();
    return;
  }
  part += Port::wattsX10() * dt;
  while (part >= 360000) { // 0.01 Wh
    part -= 360000;
    sessionCWh++;
    const uint16_t c = get(oTotCWh) + 1;
    set(oTotCWh, c % 100);
    set(oTotWh, get(oTotWh) + c / 100);
  }
  if (cur == Mode::Work || cur == Mode::Boost) {
    sessionMs += dt;
    second += dt;
    while (second >= 1000) {
      second -= 1000;
      const uint16_t s = get(oTotSec) + 1;
      set(oTotSec, s % 3600);
      set(oTotHours, get(oTotHours) + s / 3600);
    }
  }
  if (Port::ms() - savedAt > 600000) { // the iron is usually just unplugged
    savedAt = Port::ms();
    Port::save();
  }
}

// When the voltage under load falls 12 % below the idle one the limit drops by 15 % a frame,
// and it creeps back once the voltage recovers. 10 W is the floor.
int32_t sagLimit(int32_t limitX10, uint32_t seq, uint16_t idleX10, uint16_t loadX10) {
  static uint32_t seen;
  static int32_t  lim; // 0: not limiting
  if (seq != seen) {
    seen = seq;
    if (loadX10 && loadX10 * 100u < idleX10 * 88u) {
      lim = (lim ? lim : limitX10) * 85 / 100;
      lim = lim < 100 ? 100 : lim;
    } else if (lim && (!loadX10 || loadX10 * 100u > idleX10 * 93u)) {
      lim += loadX10 ? 10 : 2;
    }
  }
  if (!get(oSag) || lim >= limitX10) {
    lim = 0;
  }
  sagging = lim != 0;
  return lim ? lim : limitX10;
}

void start(bool firstStart) {
  firstRun = firstStart;
  if (firstStart) { // IronOS defaults differ: 320 degrees and a step of 1
    set(oTarget, get(oP1));
    set(oBoost, 420);
    set(oStep, 5);
    set(oSag, 1);
    Port::save();
  }
  tipAvg   = 0;
  noTip = lowV = highV = over = 0;
  sagging                     = false;
  screenOn                    = true;
  lastFrame = buttonAt = Port::ms();
  Port::target(0);
  Port::requestPd(PDV[get(oPd) & 3]);
  go(Mode::Boot);
}

void frame() {
  const uint32_t now = Port::ms(), dt = now - lastFrame < 1000 ? now - lastFrame : 0;
  lastFrame = now;
  sense();
  buttons();
  protect();
  run();
  track(dt);
  Port::target(usesPower(cur) ? activeTarget() : 0);
  if (cur == Mode::Work && !ready && temp + 4 >= get(oTarget)) {
    ready = true;
  }
  draw();
  Port::show(fb, get(oLeftHand), get(oBright), screenOn);
}
} // namespace Ember
#endif
