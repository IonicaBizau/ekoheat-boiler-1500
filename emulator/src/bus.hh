// Memory map and peripheral models for the DTX9003 (AT32UC3A-class) controller.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

constexpr uint32_t kPbaHz = 66000000;   // CPU / peripheral bus clock

// SPI slave device
struct SpiDev {
  virtual ~SpiDev() {}
  virtual uint8_t xfer(uint8_t out) = 0;
  virtual void deselect() {}
};

// SST25-series serial NOR flash holding the controller settings.
struct SstFlash : SpiDev {
  std::vector<uint8_t> mem;
  bool dirty = false, wel = false, aai = false;
  std::vector<uint8_t> cmd;
  uint32_t addr = 0, aaiAddr = 0;
  SstFlash() : mem(8u << 20, 0xFF) {}
  uint8_t xfer(uint8_t b) override;
  void deselect() override;
  void program(uint32_t a, uint8_t v) { mem[a % mem.size()] &= v; dirty = true; }
};

// Microchip AR1020 resistive touch controller (SPI mode).
struct Ar1020 : SpiDev {
  std::deque<uint8_t> out;
  std::vector<uint8_t> in;
  uint8_t regs[256] = {};
  bool enabled = false;
  int calibrating = 0;           // remaining calibration points
  uint8_t xfer(uint8_t b) override;
  void command(const std::vector<uint8_t> &pkt);
  bool ready() const { return !out.empty(); }
  void report(bool down, int x, int y);
};

// DS1390-style SPI real-time clock (BCD time registers 0x00-0x07).
struct SpiRtc : SpiDev {
  uint8_t regs[16] = {};
  std::vector<uint8_t> cmd;
  long long offset = 0;          // seconds added to host local time
  bool timeWritten = false;
  uint8_t xfer(uint8_t b) override;
  void deselect() override;
  void snapshot();
};

struct Spi {
  uint32_t mr = 0, rdr = 0, csr[4] = {};
  SpiDev *dev[4] = {};
  int active = -1;
  int selected() const;
  uint32_t read(uint32_t off);
  void write(uint32_t off, uint32_t v);
};

struct Usart {
  std::string name;
  uint32_t mr = 0, imr = 0;
  std::deque<uint8_t> rx;
  std::string txLine;
  bool log = true;
  uint32_t csr() const { return 0x202 | (rx.empty() ? 0 : 1); }
  uint32_t read(uint32_t off);
  void write(uint32_t off, uint32_t v);
};

struct Ssd1963 {
  uint16_t fb[320 * 240] = {};
  uint16_t cmd = 0;
  int arg = 0;
  int sc = 0, ec = 319, sp = 0, ep = 239, x = 0, y = 0;
  bool on = false;
  uint64_t pixelsWritten = 0;
  void writeCmd(uint16_t v);
  void writeData(uint16_t v);
};

struct TcChannel {
  uint32_t cmr = 0, cv = 0, ra = 0, rb = 0, rc = 0, sr = 0, imr = 0;
  bool enabled = false;
  double frac = 0;
};

class Bus {
public:
  Bus();
  bool loadImage(const std::string &path, std::string &err);
  void loadState(const std::string &dir);
  void saveState();

  void fetch(uint32_t a, uint8_t *p, int n);
  uint64_t read(uint32_t a, int size);
  void write(uint32_t a, int size, uint64_t v);

  // Interrupt controller
  void setIrqLine(int irq, bool on);
  bool pendingIrq(int &level, uint32_t &autovector);
  bool anyIrqPending();
  std::string irqSummary() const;

  void tick(uint64_t cycles);              // advance time-driven peripherals
  void touch(bool down, int x, int y);     // screen coordinates
  double backlight() const;                // 0..1
  uint32_t adc[8] = {512, 512, 512, 512, 512, 512, 512, 512};

  Ssd1963 lcd;
  Ar1020 touchCtl;
  SstFlash spiFlash;
  SpiRtc spiRtc;
  bool verbose = false;
  uint32_t watchAddr = 0;
  const uint32_t *watchPc = nullptr;

private:
  uint32_t mmioRead(uint32_t a);
  void mmioWrite(uint32_t a, uint32_t v);
  void flashCommand(uint32_t v);
  void updateIrqs();
  void note(const char *what, uint32_t a, uint32_t v);

  std::vector<uint8_t> sram, flash, sdram, userPage, pageBuf;
  std::string stateDir;
  bool userPageDirty = false;
  bool touchDown = false;

  uint32_t ipr[64] = {}, irr[64] = {};
  std::set<int> irqs;

  Spi spi0, spi1;
  Usart usart[4];
  TcChannel tc[3];
  uint32_t tcLastCycles = 0;
  uint64_t lastTick = 0;

  // RTC
  uint32_t rtcCtrl = 0, rtcVal = 0, rtcTop = 0xFFFFFFFF, rtcImr = 0, rtcIsr = 0;
  double rtcFrac = 0;

  // ADC, PWM, GPIO
  uint32_t adcChsr = 0, adcImr = 0, adcLast = 0;
  uint32_t pwmCmr[7] = {}, pwmCdty[7] = {}, pwmCprd[7] = {}, pwmEna = 0;
  uint32_t gpio[4][64] = {};

  std::map<uint32_t, uint32_t> misc;      // plain registers of peripherals we don't model
  std::set<uint32_t> seen;
};
