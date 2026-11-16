// AVR32A (UC3) CPU: SLEIGH decodes each instruction to p-code once; we interpret it.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ghidra { class Sleigh; class ContextInternal; class LoadImage; class OpBehavior; class DocumentStorage; }
class Bus;

struct Vn { uint64_t off = 0; uint8_t space = 0; uint8_t size = 0; };
enum : uint8_t { SP_CONST, SP_UNIQUE, SP_REG, SP_RAM };

struct POp {
  int opc = 0;
  const ghidra::OpBehavior *beh = nullptr;
  bool hasOut = false;
  Vn out;
  std::vector<Vn> in;
};

struct Insn { uint32_t len = 0; std::vector<POp> ops; };

class Cpu {
public:
  Cpu(Bus &bus, const std::string &slaPath);
  ~Cpu();
  void reset(uint32_t pc);
  // Execute one instruction (or take an interrupt). Returns false when halted.
  bool step();

  uint32_t reg(int n) const;            // R0..R15 (13=SP,14=LR,15=PC)
  void setReg(int n, uint32_t v);
  uint32_t sr() const;
  void setSr(uint32_t v);
  uint32_t sysreg(const char *name) const;

  uint32_t pc = 0;
  uint64_t cycles = 0;          // emulated CPU cycles (drives COUNT)
  bool halted = false;
  bool sleeping = false;
  std::string haltReason;
  uint32_t idleLoopPc = 0;      // FreeRTOS idle loop head; fast-forward when reached
  bool trace = false;
  struct Hist { uint32_t pc, sp, sr; };
  Hist hist[256] = {};
  unsigned histPos = 0;
  void dumpHistory(int n) const;

private:
  Insn &decode(uint32_t addr);
  uint64_t get(const Vn &v);
  void put(const Vn &v, uint64_t val);
  uint32_t r32(uint32_t off) const;
  void w32(uint32_t off, uint32_t v);
  void push(uint32_t v);
  uint32_t pop();
  bool takeInterrupt();
  void syncFlagsFromSr();
  bool callOther(const POp &op, uint32_t &nextPc);
  void syncTimerIn();
  void syncTimerOut();
  void advance(uint64_t n);

  Bus &bus;
  std::unique_ptr<ghidra::LoadImage> loader;
  std::unique_ptr<ghidra::ContextInternal> ctx;
  std::unique_ptr<ghidra::DocumentStorage> docs;
  std::unique_ptr<ghidra::Sleigh> sleigh;
  std::vector<ghidra::OpBehavior *> behaviors;
  std::vector<std::string> userOps;
  std::unordered_map<uint32_t, Insn> cache;
  std::vector<uint8_t> regs;     // register space, big-endian bytes
  std::vector<uint8_t> uniq;     // unique space
  uint32_t offSR, offEVBA, offCOUNT, offCOMPARE, offR0, offC, offZ, offN, offV, offQ, offL;
  uint32_t lastCount = 0, lastCompare = 0;
  bool compareWritten = false, countWritten = false;
};
