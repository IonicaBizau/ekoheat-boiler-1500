// ekoemu: run DTX9003 boiler-controller firmware and show its touchscreen UI.
#include "bus.hh"
#include "cpu.hh"

#include <SDL.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct Options {
  std::string image = "DTX9003 v1.73/DTX9003.uc3";
  std::string sla;
  std::string state = "emulator/state";
  std::string screenshot;
  double runSeconds = 0;
  double speed = 1.0;
  bool headless = false, verbose = false, trace = false, profile = false;
  int scale = 3;
  std::vector<std::pair<double, std::pair<int, int>>> taps;  // headless scripted touches
  struct AdcChange { double t; int ch, v; };
  std::vector<AdcChange> adcChanges;                         // scripted sensor changes, sorted by time
};

void usage() {
  fprintf(stderr,
          "usage: ekoemu [options]\n"
          "  --image PATH        firmware .uc3 (default: DTX9003 v1.73/DTX9003.uc3)\n"
          "  --state DIR         persistent settings flash (default: emulator/state)\n"
          "  --speed N           emulated-time multiplier (default 1)\n"
          "  --scale N           window scale (default 3)\n"
          "  --headless          no window\n"
          "  --run-seconds S     stop after S emulated seconds\n"
          "  --screenshot FILE   save a PNG of the panel when stopping\n"
          "  --tap T,X,Y         headless: touch (X,Y) at emulated second T (repeatable)\n"
          "  --adc CH=VALUE      raw 10-bit ADC reading for a channel\n"
          "  --adc-at T,CH=VALUE change an ADC reading at emulated second T (repeatable)\n"
          "  --verbose / --trace diagnostics\n"
          "keys: F fast-forward x20, S screenshot, Q quit\n");
}

std::string exeDir(const char *argv0) {
  std::string s(argv0);
  auto p = s.rfind('/');
  return p == std::string::npos ? "." : s.substr(0, p);
}

void writePng(const std::string &path, const uint16_t *fb, double bright) {
  const int w = 320, h = 240;
  std::vector<uint8_t> raw;
  raw.reserve((w * 3 + 1) * h);
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    for (int x = 0; x < w; x++) {
      uint16_t p = fb[y * w + x];
      int r = ((p >> 11) & 31) * 255 / 31, g = ((p >> 5) & 63) * 255 / 63, b = (p & 31) * 255 / 31;
      raw.push_back((uint8_t)(r * bright)); raw.push_back((uint8_t)(g * bright)); raw.push_back((uint8_t)(b * bright));
    }
  }
  uLongf zlen = compressBound(raw.size());
  std::vector<uint8_t> z(zlen);
  compress2(z.data(), &zlen, raw.data(), raw.size(), 6);
  z.resize(zlen);
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path.c_str()); return; }
  auto be32 = [&](uint32_t v) { uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; fwrite(b, 1, 4, f); };
  auto chunk = [&](const char *type, const std::vector<uint8_t> &d) {
    be32((uint32_t)d.size());
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), d.begin(), d.end());
    fwrite(td.data(), 1, td.size(), f);
    be32((uint32_t)crc32(0, td.data(), (uInt)td.size()));
  };
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  fwrite(sig, 1, 8, f);
  std::vector<uint8_t> ihdr = {0, 0, 1, 0x40, 0, 0, 0, 0xF0, 8, 2, 0, 0, 0};
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  fclose(f);
  fprintf(stderr, "saved %s\n", path.c_str());
}

// FreeRTOS idle task: MCALL; LDDPC; LD.W; CP.W R8,1; BR{ls}; SCALL; RJMP
uint32_t findIdleLoop(Bus &bus) {
  static const uint8_t pat[] = {0x58, 0x18, 0xfe, 0x98, 0xff, 0xfb, 0xd7, 0x33, 0xcf, 0x8b};
  std::vector<uint8_t> buf(0x78000);
  bus.fetch(0x80008000, buf.data(), (int)buf.size());
  for (size_t i = 0; i + sizeof pat < buf.size(); i += 2)
    if (memcmp(&buf[i], pat, sizeof pat) == 0) return 0x80008000 + (uint32_t)i - 8;
  return 0;
}

bool parse(int argc, char **argv, Options &o, Bus &bus) {
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { if (i + 1 >= argc) throw std::runtime_error(a + " needs a value"); return argv[++i]; };
    if (a == "--image") o.image = next();
    else if (a == "--sla") o.sla = next();
    else if (a == "--state") o.state = next();
    else if (a == "--speed") o.speed = atof(next().c_str());
    else if (a == "--scale") o.scale = atoi(next().c_str());
    else if (a == "--headless") o.headless = true;
    else if (a == "--run-seconds") o.runSeconds = atof(next().c_str());
    else if (a == "--screenshot") o.screenshot = next();
    else if (a == "--verbose") o.verbose = true;
    else if (a == "--trace") o.trace = true;
    else if (a == "--profile") o.profile = true;
    else if (a == "--tap") {
      double t; int x, y;
      if (sscanf(next().c_str(), "%lf,%d,%d", &t, &x, &y) != 3) throw std::runtime_error("--tap T,X,Y");
      o.taps.push_back({t, {x, y}});
    } else if (a == "--adc") {
      int ch, v;
      if (sscanf(next().c_str(), "%d=%d", &ch, &v) != 2 || ch < 0 || ch > 7) throw std::runtime_error("--adc CH=VALUE");
      bus.adc[ch] = v;
    } else if (a == "--adc-at") {
      double t; int ch, v;
      if (sscanf(next().c_str(), "%lf,%d=%d", &t, &ch, &v) != 3 || ch < 0 || ch > 7) throw std::runtime_error("--adc-at T,CH=VALUE");
      o.adcChanges.push_back({t, ch, v});
    } else { usage(); return false; }
  }
  std::stable_sort(o.adcChanges.begin(), o.adcChanges.end(),
                   [](const Options::AdcChange &x, const Options::AdcChange &y) { return x.t < y.t; });
  return true;
}

} // namespace

int main(int argc, char **argv) {
  Options o;
  Bus bus;
  try {
    if (!parse(argc, argv, o, bus)) return 2;
  } catch (std::exception &e) { fprintf(stderr, "%s\n", e.what()); return 2; }
  if (o.sla.empty()) o.sla = exeDir(argv[0]) + "/build/avr32a.sla";

  std::string err;
  if (!bus.loadImage(o.image, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
  bus.loadState(o.state);
  bus.verbose = o.verbose;

  Cpu cpu(bus, o.sla);
  cpu.trace = o.trace;
  if (const char *w = getenv("EKOEMU_WATCH")) { bus.watchAddr = (uint32_t)strtoul(w, nullptr, 0); bus.watchPc = &cpu.pc; }
  uint32_t entry = (uint32_t)bus.read(0x80008004, 4);   // first instruction: LDDPC PC,[0x80008004]
  cpu.reset(entry);
  cpu.idleLoopPc = findIdleLoop(bus);
  fprintf(stderr, "image %s, entry %08x, idle loop %08x\n", o.image.c_str(), entry, cpu.idleLoopPc);

  const uint64_t hz = kPbaHz;
  uint64_t stopAt = o.runSeconds > 0 ? (uint64_t)(o.runSeconds * hz) : UINT64_MAX;
  size_t nextTap = 0, nextAdc = 0;
  bool tapDown = false;
  uint64_t tapRelease = 0;

  std::map<uint32_t, uint64_t> prof;
  uint32_t breakPc = 0;
  if (const char *b = getenv("EKOEMU_BREAK")) breakPc = (uint32_t)strtoul(b, nullptr, 0);
  auto logBreak = [&]() {
    std::string str;
    uint32_t p = cpu.reg(12);
    if (p < 0x10000 || (p >= 0x80000000u && p < 0x80080000u))
      for (int i = 0; i < 40; i++) { uint8_t c = (uint8_t)bus.read(p + i, 1); if (!c) break; { char hx[8]; if (c >= 32 && c < 127) str += (char)c; else { snprintf(hx, sizeof hx, "\\x%02x", c); str += hx; } } }
    fprintf(stderr, "break %08x t=%.2fs lr=%08x r12=%08x r11=%08x r10=%08x r9=%08x r8=%08x font=%08x \"%s\"\n", cpu.pc, (double)cpu.cycles / kPbaHz,
            cpu.reg(14), cpu.reg(12), cpu.reg(11), cpu.reg(10), cpu.reg(9), cpu.reg(8), (unsigned)bus.read(0x28dc, 4), str.c_str());
  };
  auto runUntil = [&](uint64_t target) {
    uint64_t lastTick = cpu.cycles;
    while (cpu.cycles < target && !cpu.halted) {
      if (o.profile) prof[cpu.pc]++;
      if (breakPc && cpu.pc == breakPc) logBreak();
      cpu.step();
      if (cpu.cycles - lastTick >= 2000) {
        bus.tick(cpu.cycles);
        lastTick = cpu.cycles;
        while (nextAdc < o.adcChanges.size() && o.adcChanges[nextAdc].t * hz <= cpu.cycles) {
          bus.adc[o.adcChanges[nextAdc].ch] = o.adcChanges[nextAdc].v;
          nextAdc++;
        }
      }
    }
    bus.tick(cpu.cycles);
  };
  auto report = [&]() {
    fprintf(stderr, "t=%.2fs pc=%08x lr=%08x sr=%08x lcd_on=%d pixels=%llu backlight=%.2f\n", (double)cpu.cycles / hz, cpu.pc,
            cpu.reg(14), cpu.sr(), bus.lcd.on, (unsigned long long)bus.lcd.pixelsWritten, bus.backlight());
    fprintf(stderr, "  irqs: %s\n", bus.irqSummary().c_str());
  };

  try {
    if (o.headless) {
      uint64_t step = hz / 10;
      auto t0 = std::chrono::steady_clock::now();
      for (uint64_t t = 0; t < stopAt && !cpu.halted;) {
        uint64_t target = std::min(stopAt, t + step);
        while (nextTap < o.taps.size() && o.taps[nextTap].first * hz <= target) {
          uint64_t at = (uint64_t)(o.taps[nextTap].first * hz);
          runUntil(at);
          bus.touch(true, o.taps[nextTap].second.first, o.taps[nextTap].second.second);
          tapDown = true;
          tapRelease = at + hz / 10;
          runUntil(tapRelease);
          bus.touch(false, o.taps[nextTap].second.first, o.taps[nextTap].second.second);
          tapDown = false;
          nextTap++;
        }
        runUntil(target);
        t = target;
        if (o.verbose && (t % hz) == 0) report();
      }
      double real = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      report();
      fprintf(stderr, "ran %.2f emulated s in %.2f real s\n", (double)cpu.cycles / hz, real);
      if (!o.screenshot.empty()) writePng(o.screenshot, bus.lcd.fb, bus.backlight());
    } else {
      if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
      SDL_Window *win = SDL_CreateWindow("Ekoheat DTX9003", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                         320 * o.scale, 240 * o.scale, SDL_WINDOW_ALLOW_HIGHDPI);
      SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
      SDL_RenderSetLogicalSize(ren, 320, 240);
      SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, 320, 240);
      bool quit = false, down = false, fast = false;
      auto wall0 = std::chrono::steady_clock::now();
      uint64_t emu0 = 0;
      double lastSave = 0, lastTitle = 0;
      int shot = 0;
      while (!quit && !cpu.halted && cpu.cycles < stopAt) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
          if (e.type == SDL_QUIT) quit = true;
          else if (e.type == SDL_KEYDOWN) {
            auto k = e.key.keysym.sym;
            if (k == SDLK_q || k == SDLK_ESCAPE) quit = true;
            else if (k == SDLK_f) { fast = !fast; wall0 = std::chrono::steady_clock::now(); emu0 = cpu.cycles; }
            else if (k == SDLK_s) writePng("ekoemu-" + std::to_string(shot++) + ".png", bus.lcd.fb, bus.backlight());
          } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            down = true; bus.touch(true, e.button.x, e.button.y);
          } else if (e.type == SDL_MOUSEMOTION && down) {
            bus.touch(true, e.motion.x, e.motion.y);
          } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
            down = false; bus.touch(false, e.button.x, e.button.y);
          }
        }
        double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count();
        double mult = o.speed * (fast ? 20 : 1);
        uint64_t target = emu0 + (uint64_t)(wall * mult * hz);
        // Don't spend more than ~25 ms of real time per frame emulating.
        auto frameStart = std::chrono::steady_clock::now();
        while (cpu.cycles < target && !cpu.halted &&
               std::chrono::steady_clock::now() - frameStart < std::chrono::milliseconds(25))
          runUntil(std::min(target, cpu.cycles + hz / 500));
        if (cpu.cycles < target) { wall0 = std::chrono::steady_clock::now(); emu0 = cpu.cycles; }  // running slow: rebase

        SDL_UpdateTexture(tex, nullptr, bus.lcd.fb, 320 * 2);
        int b = bus.lcd.on ? (int)(255 * bus.backlight()) : 0;
        if (b < 8 && bus.lcd.on) b = 8;
        SDL_SetTextureColorMod(tex, b, b, b);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, nullptr, nullptr);
        SDL_RenderPresent(ren);

        double emuS = (double)cpu.cycles / hz;
        if (wall - lastTitle > 0.5 || wall < lastTitle) {
          lastTitle = wall;
          char t[128];
          snprintf(t, sizeof t, "Ekoheat DTX9003 — %02d:%02d emulated%s", (int)emuS / 60, (int)emuS % 60, fast ? "  [x20]" : "");
          SDL_SetWindowTitle(win, t);
        }
        if (emuS - lastSave > 5) { bus.saveState(); lastSave = emuS; }
      }
      SDL_Quit();
    }
  } catch (std::exception &e) {
    fprintf(stderr, "error: %s\n", e.what());
    cpu.halted = true;
    cpu.haltReason = e.what();
  }
  if (o.profile) {
    std::vector<std::pair<uint64_t, uint32_t>> v;
    for (auto &kv : prof) v.push_back({kv.second, kv.first});
    std::sort(v.rbegin(), v.rend());
    for (size_t i = 0; i < v.size() && i < 25; i++) fprintf(stderr, "  %08x %llu\n", v[i].second, (unsigned long long)v[i].first);
  }
  if (cpu.halted) { fprintf(stderr, "halted: %s\n", cpu.haltReason.c_str()); report(); cpu.dumpHistory(80);
    fprintf(stderr, "pxCurrentTCB(0x25b4)=%08x top=%08x\n", (uint32_t)bus.read(0x25b4, 4), (uint32_t)bus.read((uint32_t)bus.read(0x25b4, 4), 4));
    {
      auto rd = [&](uint32_t a) { return (uint32_t)bus.read(a, 4); };
      uint32_t topA = rd(0x80026ea4), lists = rd(0x80026ea8);
      fprintf(stderr, "uxTopReadyPriority@%08x=%u lists@%08x\n", topA, rd(topA), lists);
      for (int p = 0; p < 8; p++) {
        uint32_t L = lists + 20 * p;
        fprintf(stderr, " prio %d: n=%u idx=%08x end.next=%08x end.prev=%08x\n", p, rd(L), rd(L + 4), rd(L + 12), rd(L + 16));
        uint32_t it = rd(L + 12);
        for (int k = 0; k < 8 && it != L + 8 && it; k++) { fprintf(stderr, "    item %08x owner %08x cont %08x\n", it, rd(it + 12), rd(it + 16)); it = rd(it + 4); }
      }
    }
    for (int r = 0; r < 16; r++) fprintf(stderr, "R%d=%08x%s", r, cpu.reg(r), r % 4 == 3 ? "\n" : " "); }
  bus.saveState();
  return cpu.halted ? 1 : 0;
}
