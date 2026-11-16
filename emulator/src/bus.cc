#include "bus.hh"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <sys/stat.h>

namespace {
constexpr uint32_t kFlashBase = 0x80000000, kFlashSize = 512 * 1024;
constexpr uint32_t kUserPage = 0x80800000;
constexpr uint32_t kSdram = 0xD0000000, kSdramSize = 32u << 20;

uint64_t rdBE(const uint8_t *p, int n) { uint64_t r = 0; for (int i = 0; i < n; i++) r = (r << 8) | p[i]; return r; }
void wrBE(uint8_t *p, int n, uint64_t v) { for (int i = n - 1; i >= 0; i--) { p[i] = v & 0xff; v >>= 8; } }

bool readFile(const std::string &p, std::vector<uint8_t> &out) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), {});
  return true;
}
void writeFile(const std::string &p, const std::vector<uint8_t> &d) {
  std::ofstream o(p, std::ios::binary);
  o.write((const char *)d.data(), d.size());
}
} // namespace

// ---------------------------------------------------------------- SST flash
uint8_t SstFlash::xfer(uint8_t b) {
  cmd.push_back(b);
  size_t n = cmd.size();
  uint8_t c = cmd[0];
  auto addr24 = [&] { return (uint32_t)cmd[1] << 16 | cmd[2] << 8 | cmd[3]; };
  switch (c) {
    case 0x9F: { static const uint8_t id[] = {0xBF, 0x25, 0x8E}; return n >= 2 && n <= 4 ? id[n - 2] : 0xFF; }
    case 0x90: case 0xAB: return n >= 5 ? ((n - 5) % 2 ? 0x8E : 0xBF) : 0xFF;
    case 0x05: return n >= 2 ? (wel ? 2 : 0) | (aai ? 0x40 : 0) : 0xFF;
    case 0x06: wel = true; return 0xFF;
    case 0x04: wel = false; aai = false; return 0xFF;
    case 0x03: case 0x0B: {
      size_t first = c == 0x03 ? 5 : 6;
      if (n < first) return 0xFF;
      return mem[(addr24() + (n - first)) % mem.size()];
    }
    case 0x02:
      if (n == 5 && wel) program(addr24(), b);
      return 0xFF;
    case 0xAD:
      if (!aai && n == 6 && wel) { aai = true; aaiAddr = addr24(); program(aaiAddr, cmd[4]); program(aaiAddr + 1, b); aaiAddr += 2; }
      else if (aai && n == 3) { program(aaiAddr, cmd[1]); program(aaiAddr + 1, b); aaiAddr += 2; }
      return 0xFF;
    case 0x20: case 0x52: case 0xD8:
      if (n == 4 && wel) {
        uint32_t sz = c == 0x20 ? 4096 : c == 0x52 ? 32768 : 65536;
        uint32_t a = addr24() & ~(sz - 1);
        for (uint32_t i = 0; i < sz; i++) mem[(a + i) % mem.size()] = 0xFF;
        dirty = true;
      }
      return 0xFF;
    case 0x60: case 0xC7:
      if (n == 1 && wel) { std::fill(mem.begin(), mem.end(), 0xFF); dirty = true; }
      return 0xFF;
    default: return 0xFF;
  }
}

extern bool gSpiLog;
void SstFlash::deselect() {
  if (gSpiLog && !cmd.empty()) { fprintf(stderr, "[sst] cmd %02x len %zu", cmd[0], cmd.size()); for (size_t i = 1; i < cmd.size() && i < 6; i++) fprintf(stderr, " %02x", cmd[i]); fprintf(stderr, "\n"); }
  if (!cmd.empty()) {
    uint8_t c = cmd[0];
    if (c == 0x02 || c == 0x20 || c == 0x52 || c == 0xD8 || c == 0x60 || c == 0xC7) wel = false;
  }
  cmd.clear();
}

// ---------------------------------------------------------------- SPI RTC
namespace {
uint8_t bcd(int v) { return (uint8_t)((v / 10) << 4 | (v % 10)); }
int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
}

void SpiRtc::snapshot() {
  time_t t = time(nullptr) + offset;
  struct tm tm;
  localtime_r(&t, &tm);
  regs[0] = 0;
  regs[1] = bcd(tm.tm_sec);
  regs[2] = bcd(tm.tm_min);
  regs[3] = bcd(tm.tm_hour);
  regs[4] = (uint8_t)(tm.tm_wday == 0 ? 7 : tm.tm_wday);
  regs[5] = bcd(tm.tm_mday);
  regs[6] = bcd(tm.tm_mon + 1);
  regs[7] = bcd(tm.tm_year % 100);
}

uint8_t SpiRtc::xfer(uint8_t b) {
  cmd.push_back(b);
  if (cmd.size() == 1) { if (!(b & 0x80)) snapshot(); return 0xFF; }
  uint8_t reg = (uint8_t)(((cmd[0] & 0x7F) + cmd.size() - 2) & 0x0F);
  if (cmd[0] & 0x80) {
    regs[reg] = b;
    if (reg >= 1 && reg <= 7) timeWritten = true;
    return 0xFF;
  }
  return regs[reg];
}

void SpiRtc::deselect() {
  if (timeWritten) {
    struct tm tm = {};
    tm.tm_sec = unbcd(regs[1] & 0x7F);
    tm.tm_min = unbcd(regs[2] & 0x7F);
    tm.tm_hour = unbcd(regs[3] & 0x3F);
    tm.tm_mday = unbcd(regs[5] & 0x3F);
    tm.tm_mon = unbcd(regs[6] & 0x1F) - 1;
    tm.tm_year = 100 + unbcd(regs[7]);
    tm.tm_isdst = -1;
    offset = (long long)mktime(&tm) - (long long)time(nullptr);
    timeWritten = false;
  }
  cmd.clear();
}

// ---------------------------------------------------------------- AR1020
uint8_t Ar1020::xfer(uint8_t b) {
  if (!in.empty()) {                       // inside a command packet
    in.push_back(b);
    if (in.size() >= 2 && in.size() == (size_t)in[1] + 2) { command(in); in.clear(); }
    return 0x4D;
  }
  if (b == 0x55) { in.push_back(b); return 0x4D; }
  if (out.empty()) return 0x4D;
  uint8_t r = out.front();
  out.pop_front();
  return r;
}

bool gSpiLog = false;
void Ar1020::command(const std::vector<uint8_t> &p) {
  if (gSpiLog) { fprintf(stderr, "[ar1020] cmd"); for (auto b : p) fprintf(stderr, " %02x", b); fprintf(stderr, "\n"); }
  if (p.size() < 3) return;
  uint8_t c = p[2];
  std::vector<uint8_t> data;
  switch (c) {
    case 0x10: data = {0x01, 0x05, 0x0A}; break;           // GET_VERSION
    case 0x12: enabled = true; break;                      // TOUCH_ENABLE
    case 0x13: enabled = false; break;                     // TOUCH_DISABLE
    case 0x20: if (p.size() >= 5) data = {regs[p[4]]}; break;   // REGISTER_READ
    case 0x21: if (p.size() >= 7) regs[p[4]] = p[6]; break;     // REGISTER_WRITE
    case 0x22: data = {0x20}; break;                       // REGISTER_START_ADDRESS
    case 0x14: calibrating = 4; break;                     // CALIBRATE: next 4 touches are targets
    default: break;
  }
  out.push_back(0x55);
  out.push_back((uint8_t)(2 + data.size()));
  out.push_back(0x00);
  out.push_back(c);
  for (auto d : data) out.push_back(d);
}

void Ar1020::report(bool down, int x, int y) {
  if (calibrating) {                       // each calibration touch is acknowledged, not reported
    if (down) { calibrating--; for (uint8_t b : {0x55, 0x02, 0x00, 0x14}) out.push_back(b); }
    return;
  }
  int rx = x * 4095 / 319, ry = y * 4095 / 239;
  out.push_back(0x80 | (down ? 1 : 0));
  out.push_back(rx & 0x7F);
  out.push_back((rx >> 7) & 0x1F);
  out.push_back(ry & 0x7F);
  out.push_back((ry >> 7) & 0x1F);
}

// ---------------------------------------------------------------- SPI
extern bool gSpiLog;
int Spi::selected() const {
  uint32_t pcs = (mr >> 16) & 0xF;
  if (!(pcs & 1)) return 0;
  if (!(pcs & 2)) return 1;
  if (!(pcs & 4)) return 2;
  if (!(pcs & 8)) return 3;
  return -1;
}

uint32_t Spi::read(uint32_t off) {
  switch (off) {
    case 0x04: return mr;
    case 0x08: return rdr;
    case 0x10: return 0x203 | (1u << 16);         // RDRF, TDRE, TXEMPTY, SPIENS
    default: return off >= 0x30 && off < 0x40 ? csr[(off - 0x30) / 4] : 0;
  }
}

void Spi::write(uint32_t off, uint32_t v) {
  switch (off) {
    case 0x00:
      if ((v & (1u << 24)) && active >= 0 && dev[active]) { dev[active]->deselect(); active = -1; }
      break;
    case 0x04: {
      mr = v;
      int s = selected();
      if (s != active && active >= 0 && dev[active]) dev[active]->deselect();
      active = s;
      break;
    }
    case 0x0C: {
      int s = selected();
      if (gSpiLog) { static int n = 0; if (n++ < 60) fprintf(stderr, "[spi] mr=%08x cs=%d tdr=%08x\n", mr, s, v); }
      if (s != active) { if (active >= 0 && dev[active]) dev[active]->deselect(); active = s; }
      rdr = (s >= 0 && dev[s]) ? dev[s]->xfer(v & 0xFF) : 0xFF;
      break;
    }
    default:
      if (off >= 0x30 && off < 0x40) csr[(off - 0x30) / 4] = v;
  }
}

// ---------------------------------------------------------------- USART
uint32_t Usart::read(uint32_t off) {
  switch (off) {
    case 0x04: return mr;
    case 0x10: return imr;
    case 0x14: return csr();
    case 0x18: { if (rx.empty()) return 0; uint8_t b = rx.front(); rx.pop_front(); return b; }
    default: return 0;
  }
}

void Usart::write(uint32_t off, uint32_t v) {
  switch (off) {
    case 0x04: mr = v; break;
    case 0x08: imr |= v; break;
    case 0x0C: imr &= ~v; break;
    case 0x1C: {
      char c = (char)(v & 0xFF);
      if (!log) break;
      if (c == '\n' || txLine.size() > 200) { fprintf(stderr, "[%s] %s\n", name.c_str(), txLine.c_str()); txLine.clear(); }
      else if (c != '\r') {
        if (c >= 32 && c < 127) txLine += c;
        else { char h[8]; snprintf(h, sizeof h, "<%02x>", (uint8_t)c); txLine += h; }
      }
      break;
    }
  }
}

// ---------------------------------------------------------------- SSD1963
void Ssd1963::writeCmd(uint16_t v) {
  cmd = v & 0xFF;
  arg = 0;
  if (cmd == 0x2C) { x = sc; y = sp; }
  if (cmd == 0x29) on = true;
  if (cmd == 0x28) on = false;
}

void Ssd1963::writeData(uint16_t v) {
  int a = arg++;
  switch (cmd) {
    case 0x2A:
      if (a == 0) sc = (v & 0xFF) << 8; else if (a == 1) sc |= v & 0xFF;
      else if (a == 2) ec = (v & 0xFF) << 8; else if (a == 3) ec |= v & 0xFF;
      break;
    case 0x2B:
      if (a == 0) sp = (v & 0xFF) << 8; else if (a == 1) sp |= v & 0xFF;
      else if (a == 2) ep = (v & 0xFF) << 8; else if (a == 3) ep |= v & 0xFF;
      break;
    case 0x2C: case 0x3C:
      if (x < 320 && y < 240) fb[y * 320 + x] = v;
      pixelsWritten++;
      if (++x > ec) { x = sc; if (++y > ep) y = sp; }
      break;
  }
}

// ---------------------------------------------------------------- Bus
Bus::Bus()
    : sram(0x10000, 0), flash(kFlashSize, 0xFF), sdram(kSdramSize, 0), userPage(512, 0xFF), pageBuf(512, 0xFF) {
  const char *names[4] = {"usart0", "usart1", "usart2", "usart3"};
  for (int i = 0; i < 4; i++) usart[i].name = names[i];
  spi1.dev[1] = &spiFlash;
  spi1.dev[2] = &touchCtl;
  spi1.dev[3] = &spiRtc;
}

bool Bus::loadImage(const std::string &path, std::string &err) {
  std::vector<uint8_t> f;
  if (!readFile(path, f)) { err = "cannot read " + path; return false; }
  if (f.size() < 25 || memcmp(f.data(), "AVR32", 5) != 0) { err = "not a DTX9003 .uc3 image"; return false; }
  size_t n = f.size() - 25;
  if (0x8000 + n > flash.size()) { err = "image too large"; return false; }
  memcpy(&flash[0x8000], &f[25], n);
  // crt0 copies .data in 8-byte steps and reads 4 bytes past the image end.
  size_t end = 0x8000 + n;
  for (size_t i = end; i < end + 8 && i < flash.size(); i++) flash[i] = 0;
  return true;
}

void Bus::loadState(const std::string &dir) {
  stateDir = dir;
  gSpiLog = getenv("EKOEMU_SPILOG") != nullptr;
  mkdir(dir.c_str(), 0755);
  std::vector<uint8_t> d;
  if (readFile(dir + "/spiflash.bin", d) && d.size() == spiFlash.mem.size()) spiFlash.mem = d;
  if (readFile(dir + "/userpage.bin", d) && d.size() == userPage.size()) userPage = d;
}

void Bus::saveState() {
  if (stateDir.empty()) return;
  if (spiFlash.dirty) { writeFile(stateDir + "/spiflash.bin", spiFlash.mem); spiFlash.dirty = false; }
  if (userPageDirty) { writeFile(stateDir + "/userpage.bin", userPage); userPageDirty = false; }
}

void Bus::note(const char *what, uint32_t a, uint32_t v) {
  if (!verbose) return;
  if (seen.insert(a).second) fprintf(stderr, "[bus] first %s %08x = %08x\n", what, a, v);
}

void Bus::fetch(uint32_t a, uint8_t *p, int n) {
  for (int i = 0; i < n; i++) {
    uint32_t x = a + i - kFlashBase;
    p[i] = x < flash.size() ? flash[x] : 0;
  }
}

uint64_t Bus::read(uint32_t a, int size) {
  if (size == 8) return read(a, 4) << 32 | read(a + 4, 4);
  if (a < sram.size()) return rdBE(&sram[a], size);
  if (a - kSdram < kSdramSize) return rdBE(&sdram[a - kSdram], size);
  if (a - kFlashBase < kFlashSize) return rdBE(&flash[a - kFlashBase], size);
  if (a - kUserPage < 512) return rdBE(&userPage[a - kUserPage], size);
  if (a >= 0xFFFE0000) {
    uint32_t w = mmioRead(a & ~3u);
    int shift = (4 - size - (a & 3)) * 8;
    return size == 4 ? w : (w >> shift) & ((1u << (size * 8)) - 1);
  }
  if ((a & 0xFFF00000) == 0xC0000000) return 0;
  note("read of unmapped", a, 0);
  return 0;
}

void Bus::write(uint32_t a, int size, uint64_t v) {
  if (size == 8) { write(a, 4, v >> 32); write(a + 4, 4, v & 0xFFFFFFFF); return; }
  if (watchAddr && a <= watchAddr + 3 && a + size > watchAddr)
    fprintf(stderr, "[watch] pc=%08x write %08x size %d = %llx\n", watchPc ? *watchPc : 0, a, size, (unsigned long long)v);
  if (a < sram.size()) { wrBE(&sram[a], size, v); return; }
  if (a - kSdram < kSdramSize) { wrBE(&sdram[a - kSdram], size, v); return; }
  if (a - kFlashBase < kFlashSize || a - kUserPage < 512) {   // goes to the flash page buffer
    wrBE(&pageBuf[a & 0x1FF], size, v);
    return;
  }
  if ((a & 0xFFF00000) == 0xC0000000) {
    if (a & 0x80000) lcd.writeData((uint16_t)v); else lcd.writeCmd((uint16_t)v);
    return;
  }
  if (a >= 0xFFFE0000) {
    if (verbose && (a & ~3u) == 0xFFFE1404) fprintf(stderr, "[flashc] write %08x size %d = %llx\n", a, size, (unsigned long long)v);
    if (size == 4) mmioWrite(a, (uint32_t)v);
    else {
      uint32_t al = a & ~3u, w = mmioRead(al);
      int shift = (4 - size - (a & 3)) * 8;
      uint32_t m = ((1u << (size * 8)) - 1) << shift;
      mmioWrite(al, (w & ~m) | (((uint32_t)v << shift) & m));
    }
    return;
  }
  note("write to unmapped", a, (uint32_t)v);
}

void Bus::flashCommand(uint32_t v) {
  uint32_t cmd = v & 0x3F, page = (v >> 8) & 0xFFFF;
  if (verbose) fprintf(stderr, "[flashc] cmd %u page %u buf[0..8]=%02x%02x%02x%02x%02x%02x%02x%02x\n", cmd, page,
                       pageBuf[0], pageBuf[1], pageBuf[2], pageBuf[3], pageBuf[4], pageBuf[5], pageBuf[6], pageBuf[7]);
  switch (cmd) {
    case 1:   // write page
      if (page * 512 < flash.size())
        for (int i = 0; i < 512; i++) flash[page * 512 + i] &= pageBuf[i];
      break;
    case 2:   // erase page
      if (page * 512 < flash.size()) std::fill(&flash[page * 512], &flash[page * 512] + 512, 0xFF);
      break;
    case 3: std::fill(pageBuf.begin(), pageBuf.end(), 0xFF); break;
    case 13:  // write user page
      for (int i = 0; i < 512; i++) userPage[i] &= pageBuf[i];
      userPageDirty = true;
      break;
    case 14: std::fill(userPage.begin(), userPage.end(), 0xFF); userPageDirty = true; break;
    default: break;
  }
}

uint32_t Bus::mmioRead(uint32_t a) {
  uint32_t off;
  if (a - 0xFFFE1400 < 0x400) {                         // FLASHC
    off = a - 0xFFFE1400;
    if (off == 0x08) return 1;                          // FRDY
    return misc[a];
  }
  if (a - 0xFFFF0800 < 0x400) {                         // INTC
    off = a - 0xFFFF0800;
    if (off < 0x100) return ipr[off / 4];
    if (off < 0x200) return irr[(off - 0x100) / 4];
    if (off < 0x210) {
      int level = 3 - (int)(off - 0x200) / 4;
      for (int g = 0; g < 64; g++) if (irr[g] && (int)(ipr[g] >> 30) == level) return g;
      return 0;
    }
    return 0;
  }
  if (a - 0xFFFF0C00 < 0x100) {                         // PM
    off = a - 0xFFFF0C00;
    if (off == 0x54) return 0xFFFFFFFF;                 // all clocks/PLLs ready
    return misc[a];
  }
  if (a - 0xFFFF0D00 < 0x30) {                          // RTC
    switch (a - 0xFFFF0D00) {
      case 0x00: return rtcCtrl & ~0x10u;
      case 0x04: return rtcVal;
      case 0x08: return rtcTop;
      case 0x18: return rtcImr;
      case 0x1C: return rtcIsr;
      default: return 0;
    }
  }
  if (a - 0xFFFF1000 < 0x400) {                         // GPIO
    off = a - 0xFFFF1000;
    int port = off / 0x100, r = (off % 0x100) / 4;
    if ((off % 0x100) == 0x60) {
      uint32_t out = gpio[port][0x50 / 4], oe = gpio[port][0x40 / 4];
      uint32_t inputs = 0xFFFFFFFF;
      if (port == 0) inputs = touchCtl.ready() ? inputs : inputs & ~(1u << 10);
      return (out & oe) | (inputs & ~oe);
    }
    return gpio[port][r & ~3];
  }
  for (int i = 0; i < 4; i++)
    if (a - (0xFFFF1400 + 0x400 * i) < 0x100) return usart[i].read(a - (0xFFFF1400 + 0x400 * i));
  if (a - 0xFFFF2400 < 0x100) return spi0.read(a - 0xFFFF2400);
  if (a - 0xFFFF2800 < 0x100) return spi1.read(a - 0xFFFF2800);
  if (a - 0xFFFF3000 < 0x400) {                         // PWM
    off = a - 0xFFFF3000;
    if (off == 0x0C) return pwmEna;
    if (off >= 0x200 && off < 0x200 + 7 * 0x20) {
      int ch = (off - 0x200) / 0x20, r = (off - 0x200) % 0x20;
      if (r == 0) return pwmCmr[ch];
      if (r == 4) return pwmCdty[ch];
      if (r == 8) return pwmCprd[ch];
      return 0;
    }
    return misc[a];
  }
  if (a - 0xFFFF3800 < 0xC0) {                          // TC
    off = a - 0xFFFF3800;
    TcChannel &c = tc[off / 0x40];
    switch (off % 0x40) {
      case 0x04: return c.cmr;
      case 0x10: return c.cv;
      case 0x14: return c.ra;
      case 0x18: return c.rb;
      case 0x1C: return c.rc;
      case 0x20: { uint32_t s = c.sr | (c.enabled ? 0x10000 : 0); c.sr = 0; updateIrqs(); return s; }
      case 0x2C: return c.imr;
      default: return 0;
    }
  }
  if (a - 0xFFFF3C00 < 0x100) {                         // ADC
    off = a - 0xFFFF3C00;
    if (off == 0x18) return adcChsr;
    if (off == 0x1C) return (adcChsr & 0xFF) | 0x10000;
    if (off == 0x20) return adcLast;
    if (off == 0x2C) return adcImr;
    if (off >= 0x30 && off < 0x50) return adcLast = adc[(off - 0x30) / 4] & 0x3FF;
    return 0;
  }
  uint32_t v = misc[a];
  note("read", a, v);
  return v;
}

void Bus::mmioWrite(uint32_t a, uint32_t v) {
  uint32_t off;
  if (a - 0xFFFE1400 < 0x400) {
    if (a - 0xFFFE1400 == 0x04) flashCommand(v);
    misc[a] = v;
    return;
  }
  if (a - 0xFFFF0800 < 0x400) {
    off = a - 0xFFFF0800;
    if (off < 0x100) ipr[off / 4] = v;
    return;
  }
  if (a - 0xFFFF0D00 < 0x30) {
    switch (a - 0xFFFF0D00) {
      case 0x00: rtcCtrl = v; break;
      case 0x04: rtcVal = v; break;
      case 0x08: rtcTop = v; break;
      case 0x10: rtcImr |= v; break;
      case 0x14: rtcImr &= ~v; break;
      case 0x20: rtcIsr &= ~v; break;
    }
    updateIrqs();
    return;
  }
  if (a - 0xFFFF1000 < 0x400) {
    off = a - 0xFFFF1000;
    int port = off / 0x100, r = (off % 0x100) / 4, base = r & ~3;
    switch (r & 3) {
      case 0: gpio[port][base] = v; break;
      case 1: gpio[port][base] |= v; break;
      case 2: gpio[port][base] &= ~v; break;
      case 3: gpio[port][base] ^= v; break;
    }
    return;
  }
  for (int i = 0; i < 4; i++)
    if (a - (0xFFFF1400 + 0x400 * i) < 0x100) { usart[i].write(a - (0xFFFF1400 + 0x400 * i), v); updateIrqs(); return; }
  if (a - 0xFFFF2400 < 0x100) { spi0.write(a - 0xFFFF2400, v); return; }
  if (a - 0xFFFF2800 < 0x100) { spi1.write(a - 0xFFFF2800, v); return; }
  if (a - 0xFFFF3000 < 0x400) {
    off = a - 0xFFFF3000;
    if (off == 0x04) pwmEna |= v;
    else if (off == 0x08) pwmEna &= ~v;
    else if (off >= 0x200 && off < 0x200 + 7 * 0x20) {
      int ch = (off - 0x200) / 0x20, r = (off - 0x200) % 0x20;
      if (r == 0) pwmCmr[ch] = v;
      else if (r == 4) pwmCdty[ch] = v;
      else if (r == 8) pwmCprd[ch] = v;
      else if (r == 0x10) { if (pwmCmr[ch] & (1u << 10)) pwmCprd[ch] = v; else pwmCdty[ch] = v; }
    }
    misc[a] = v;
    return;
  }
  if (a - 0xFFFF3800 < 0xC0) {
    off = a - 0xFFFF3800;
    TcChannel &c = tc[off / 0x40];
    switch (off % 0x40) {
      case 0x00:
        if (v & 1) c.enabled = true;
        if (v & 2) c.enabled = false;
        if (v & 4) c.cv = 0;
        break;
      case 0x04: c.cmr = v; break;
      case 0x14: c.ra = v; break;
      case 0x18: c.rb = v; break;
      case 0x1C: c.rc = v; break;
      case 0x24: c.imr |= v; break;
      case 0x28: c.imr &= ~v; break;
    }
    updateIrqs();
    return;
  }
  if (a - 0xFFFF3C00 < 0x100) {
    off = a - 0xFFFF3C00;
    if (off == 0x10) adcChsr |= v;
    else if (off == 0x14) adcChsr &= ~v;
    else if (off == 0x24) adcImr |= v;
    else if (off == 0x28) adcImr &= ~v;
    return;
  }
  note("write", a, v);
  misc[a] = v;
}

void Bus::setIrqLine(int irq, bool on) {
  if (on) irqs.insert(irq); else irqs.erase(irq);
  int g = irq / 32;
  uint32_t bit = 1u << (irq % 32);
  if (on) irr[g] |= bit; else irr[g] &= ~bit;
}

void Bus::updateIrqs() {
  setIrqLine(40, (rtcIsr & rtcImr) != 0);
  setIrqLine(160, (usart[0].csr() & usart[0].imr) != 0);
  for (int i = 0; i < 3; i++) setIrqLine(448 + i, (tc[i].sr & tc[i].imr) != 0);
}

bool Bus::pendingIrq(int &level, uint32_t &autovector) {
  int best = -1, bestLevel = -1;
  for (int g = 0; g < 64; g++) {
    if (!irr[g]) continue;
    int l = ipr[g] >> 30;
    if (l > bestLevel) { bestLevel = l; best = g; }
  }
  if (best < 0) return false;
  level = bestLevel;
  autovector = ipr[best] & 0x3FFF;
  return true;
}

bool Bus::anyIrqPending() {
  for (int g = 0; g < 64; g++) if (irr[g]) return true;
  return false;
}

void Bus::tick(uint64_t cycles) {
  uint64_t dc = cycles - lastTick;
  lastTick = cycles;
  double dt = (double)dc / kPbaHz;

  // RTC
  if (rtcCtrl & 1) {
    double clk = (rtcCtrl & 8) ? 32768.0 : 115000.0;
    int psel = (rtcCtrl >> 8) & 0xF;
    rtcFrac += dt * clk / (double)(2u << psel);
    while (rtcFrac >= 1.0) {
      rtcFrac -= 1.0;
      if (rtcVal >= rtcTop) { rtcVal = 0; rtcIsr |= 1; } else rtcVal++;
    }
  }

  // Timer/counters
  static const double div[5] = {0, 2, 8, 32, 128};
  for (auto &c : tc) {
    if (!c.enabled) continue;
    int clks = c.cmr & 7;
    double hz = clks == 0 ? 32768.0 : clks < 5 ? kPbaHz / div[clks] : 0;
    if (hz == 0) continue;
    c.frac += dt * hz;
    uint64_t n = (uint64_t)c.frac;
    c.frac -= n;
    if (!n) continue;
    bool rcTrig = (c.cmr & (1u << 15)) ? ((c.cmr >> 13) & 3) == 2 : (c.cmr & (1u << 14));
    uint64_t cv = c.cv + n;
    if (c.ra && c.cv < c.ra && cv >= c.ra) c.sr |= 4;
    if (c.rb && c.cv < c.rb && cv >= c.rb) c.sr |= 8;
    if (c.rc && c.cv < c.rc && cv >= c.rc) { c.sr |= 0x10; if (rcTrig) cv = c.rc ? (cv - c.rc) % c.rc : 0; }
    if (cv > 0xFFFF) { c.sr |= 1; cv &= 0xFFFF; }
    c.cv = (uint32_t)cv;
  }
  updateIrqs();
}

void Bus::touch(bool down, int x, int y) {
  if (x < 0) x = 0; if (x > 319) x = 319;
  if (y < 0) y = 0; if (y > 239) y = 239;
  if (down && touchCtl.out.size() > 5) return;   // don't flood while dragging
  if (down && touchCtl.calibrating && touchDown) return;
  touchDown = down;
  touchCtl.report(down, x, y);
}

double Bus::backlight() const {
  // The backlight PWM is active-low: duty 1/322 = full brightness.
  for (int ch = 0; ch < 7; ch++) {
    if (pwmCprd[ch] == 0x142 || (ch == 2 && pwmCprd[ch])) {
      double d = (double)pwmCdty[ch] / pwmCprd[ch];
      if (d < 0) d = 0; if (d > 1) d = 1;
      return 1.0 - d;
    }
  }
  return 1.0;
}

std::string Bus::irqSummary() const {
  std::string r;
  char b[64];
  for (int irq : irqs) {
    int g = irq / 32;
    snprintf(b, sizeof b, "%d(g%d L%u av%x) ", irq, g, ipr[g] >> 30, ipr[g] & 0x3FFF);
    r += b;
  }
  return r;
}
