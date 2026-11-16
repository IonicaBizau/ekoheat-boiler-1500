#include "cpu.hh"
#include "bus.hh"

#include "loadimage.hh"
#include "opbehavior.hh"
#include "sleigh.hh"

#include <cstdio>
#include <sstream>
#include <stdexcept>

using namespace ghidra;

namespace {

class BusImage : public LoadImage {
public:
  explicit BusImage(Bus &b) : LoadImage("firmware"), bus(b) {}
  void loadFill(uint1 *ptr, int4 size, const Address &addr) override {
    bus.fetch((uint32_t)addr.getOffset(), ptr, size);
  }
  string getArchType() const override { return "avr32"; }
  void adjustVma(long) override {}
private:
  Bus &bus;
};

class Collect : public PcodeEmit {
public:
  Collect(Insn &i, const std::vector<OpBehavior *> &b) : insn(i), beh(b) {}
  void dump(const Address &, OpCode opc, VarnodeData *outvar, VarnodeData *vars, int4 isize) override {
    POp op;
    op.opc = opc;
    op.beh = (size_t)opc < beh.size() ? beh[opc] : nullptr;
    if (outvar) { op.hasOut = true; op.out = conv(*outvar); }
    for (int i = 0; i < isize; i++) op.in.push_back(conv(vars[i]));
    insn.ops.push_back(std::move(op));
  }
  static Vn conv(const VarnodeData &d) {
    Vn v;
    v.off = d.offset;
    v.size = (uint8_t)d.size;
    switch (d.space->getType()) {
      case IPTR_CONSTANT: v.space = SP_CONST; break;
      case IPTR_INTERNAL: v.space = SP_UNIQUE; break;
      case IPTR_PROCESSOR:
        v.space = d.space->getName() == "register" ? SP_REG : SP_RAM; break;
      default: v.space = SP_RAM; break;
    }
    return v;
  }
private:
  Insn &insn;
  const std::vector<OpBehavior *> &beh;
};

inline uint64_t mask(int size) { return size >= 8 ? ~0ull : ((1ull << (size * 8)) - 1); }

} // namespace

Cpu::Cpu(Bus &b, const std::string &slaPath) : bus(b) {
  AttributeId::initialize();
  ElementId::initialize();
  loader.reset(new BusImage(bus));
  ctx.reset(new ContextInternal());
  sleigh.reset(new Sleigh(loader.get(), ctx.get()));
  docs.reset(new DocumentStorage());
  std::istringstream xml("<sleigh>" + slaPath + "</sleigh>");
  Element *root = docs->parseDocument(xml)->getRoot();
  docs->registerTag(root);
  sleigh->initialize(*docs);
  OpBehavior::registerInstructions(behaviors, sleigh.get());
  sleigh->getUserOpNames(userOps);

  regs.assign(0x2000, 0);
  uniq.assign(0x40000, 0);
  auto off = [&](const char *n) { return (uint32_t)sleigh->getRegister(n).offset; };
  offSR = off("SR"); offEVBA = off("EVBA"); offCOUNT = off("COUNT"); offCOMPARE = off("COMPARE");
  offR0 = off("R0"); offC = off("C"); offZ = off("Z"); offN = off("N"); offV = off("V");
  offQ = off("Q"); offL = off("L");
}

Cpu::~Cpu() {
  for (auto *b : behaviors) delete b;
}

void Cpu::reset(uint32_t start) {
  std::fill(regs.begin(), regs.end(), 0);
  pc = start;
  setSr(0x00410000);  // supervisor mode, global interrupt mask set
}

uint32_t Cpu::r32(uint32_t o) const {
  return (uint32_t)regs[o] << 24 | (uint32_t)regs[o + 1] << 16 | (uint32_t)regs[o + 2] << 8 | regs[o + 3];
}
void Cpu::w32(uint32_t o, uint32_t v) {
  regs[o] = v >> 24; regs[o + 1] = v >> 16; regs[o + 2] = v >> 8; regs[o + 3] = v;
}
uint32_t Cpu::reg(int n) const { return n == 15 ? pc : r32(offR0 + 4 * n); }
void Cpu::setReg(int n, uint32_t v) { if (n == 15) pc = v; else w32(offR0 + 4 * n, v); }
uint32_t Cpu::sr() const { return r32(offSR); }
void Cpu::setSr(uint32_t v) { w32(offSR, v); syncFlagsFromSr(); }
uint32_t Cpu::sysreg(const char *name) const { return r32((uint32_t)sleigh->getRegister(name).offset); }

void Cpu::syncFlagsFromSr() {
  uint32_t s = r32(offSR);
  regs[offC] = s & 1; regs[offZ] = (s >> 1) & 1; regs[offN] = (s >> 2) & 1;
  regs[offV] = (s >> 3) & 1; regs[offQ] = (s >> 4) & 1; regs[offL] = (s >> 5) & 1;
}

Insn &Cpu::decode(uint32_t addr) {
  auto it = cache.find(addr);
  if (it != cache.end()) return it->second;
  Insn insn;
  Collect emit(insn, behaviors);
  try {
    insn.len = sleigh->oneInstruction(emit, Address(sleigh->getDefaultCodeSpace(), addr));
  } catch (LowlevelError &e) {
    throw std::runtime_error("decode error at " + std::to_string(addr) + ": " + e.explain);
  }
  for (auto &op : insn.ops) {
    auto chk = [&](const Vn &v) {
      if (v.space == SP_UNIQUE && v.off + v.size > uniq.size()) uniq.resize(v.off + v.size + 64);
      if (v.size > 8) throw std::runtime_error("varnode > 8 bytes");
    };
    if (op.hasOut) chk(op.out);
    for (auto &v : op.in) chk(v);
  }
  return cache.emplace(addr, std::move(insn)).first->second;
}

uint64_t Cpu::get(const Vn &v) {
  switch (v.space) {
    case SP_CONST: return v.off & mask(v.size);
    case SP_UNIQUE: case SP_REG: {
      const uint8_t *p = (v.space == SP_REG ? regs.data() : uniq.data()) + v.off;
      uint64_t r = 0;
      for (int i = 0; i < v.size; i++) r = (r << 8) | p[i];
      return r;
    }
    default: return bus.read((uint32_t)v.off, v.size);
  }
}

void Cpu::put(const Vn &v, uint64_t val) {
  val &= mask(v.size);
  switch (v.space) {
    case SP_UNIQUE: case SP_REG: {
      uint8_t *p = (v.space == SP_REG ? regs.data() : uniq.data()) + v.off;
      for (int i = v.size - 1; i >= 0; i--) { p[i] = val & 0xff; val >>= 8; }
      if (v.space == SP_REG && v.size == 4) {
        if (v.off == offSR) syncFlagsFromSr();
        else if (v.off == offCOMPARE) compareWritten = true;
        else if (v.off == offCOUNT) countWritten = true;
      }
      return;
    }
    default: bus.write((uint32_t)v.off, v.size, val);
  }
}

void Cpu::push(uint32_t v) {
  uint32_t sp = reg(13) - 4;
  setReg(13, sp);
  bus.write(sp, 4, v);
}
uint32_t Cpu::pop() {
  uint32_t sp = reg(13);
  uint32_t v = (uint32_t)bus.read(sp, 4);
  setReg(13, sp + 4);
  return v;
}

// AVR32A interrupt entry: stack R8-R12, LR, PC, SR on the system stack.
bool Cpu::takeInterrupt() {
  uint32_t s = sr();
  if (s & (1u << 16)) return false;                 // GM
  int level; uint32_t autovector;
  if (!bus.pendingIrq(level, autovector)) return false;
  if (s & (1u << (17 + level))) return false;        // IxM
  int mode = (s >> 22) & 7;
  if (mode >= 6) return false;                       // exception/NMI
  if (mode >= 2 && mode - 2 >= level) return false;  // already at same/higher level
  for (int r = 8; r <= 12; r++) push(reg(r));
  push(reg(14));
  push(pc);
  push(s);
  uint32_t ns = (s & ~(7u << 22)) | ((uint32_t)(2 + level) << 22);
  for (int l = 0; l <= level; l++) ns |= 1u << (17 + l);
  setSr(ns);
  pc = r32(offEVBA) + autovector;
  sleeping = false;
  return true;
}

void Cpu::syncTimerIn() {
  w32(offCOUNT, lastCount);
}

void Cpu::syncTimerOut() {
  if (compareWritten) { lastCompare = r32(offCOMPARE); bus.setIrqLine(0, false); compareWritten = false; }
  if (countWritten) { lastCount = r32(offCOUNT); countWritten = false; }
}

bool Cpu::callOther(const POp &op, uint32_t &next) {
  const std::string &name = userOps[op.in[0].off];
  if (name == "CheckAndRestoreInterupt") {          // RETE
    int mode = (sr() >> 22) & 7;
    uint32_t s = pop();
    uint32_t ret = pop();
    if (mode >= 2 && mode <= 5) {
      setReg(14, pop());
      for (int r = 12; r >= 8; r--) setReg(r, pop());
    }
    setSr(s);
    next = ret;
    return true;
  }
  if (name == "CheckAndRestoreSupervisor") {        // RETS
    uint32_t s = pop();
    next = pop();
    setSr(s);
    return true;
  }
  if (name == "SupervisorCallSetup") {              // SCALL
    push(pc + 2);
    push(sr());
    setSr((sr() & ~(7u << 22)) | (1u << 22));
    next = r32(offEVBA) + 0x100;
    return true;
  }
  if (name == "doSleep") {
    if (op.in.size() > 1 && (get(op.in[1]) & 0x80)) setSr(sr() & ~(1u << 16));
    sleeping = true;
    return false;
  }
  if (name == "cacheOp" || name == "CacheFetch" || name == "SynchMemory") return false;
  halted = true;
  char buf[96];
  snprintf(buf, sizeof buf, "unhandled user op %s at %08x", name.c_str(), pc);
  haltReason = buf;
  return true;
}

bool Cpu::step() {
  if (halted) return false;
  if (takeInterrupt()) return true;
  if (sleeping) {
    advance(lastCompare && lastCount < lastCompare ? lastCompare - lastCount : 64);
    return true;
  }

  hist[histPos++ & 255] = {pc, reg(13), sr()};
  Insn &insn = decode(pc);
  uint32_t next = pc + insn.len;
  w32(offR0 + 4 * 15, pc);
  syncTimerIn();
  if (trace) fprintf(stderr, "%08x\n", pc);

  const auto &ops = insn.ops;
  bool branched = false;
  for (size_t i = 0; i < ops.size(); i++) {
    const POp &op = ops[i];
    switch (op.opc) {
      case CPUI_COPY: put(op.out, get(op.in[0])); break;
      case CPUI_LOAD: put(op.out, bus.read((uint32_t)get(op.in[1]), op.out.size)); break;
      case CPUI_STORE: bus.write((uint32_t)get(op.in[1]), op.in[2].size, get(op.in[2])); break;
      case CPUI_BRANCH: case CPUI_CBRANCH: {
        if (op.opc == CPUI_CBRANCH && !get(op.in[1])) break;
        if (op.in[0].space == SP_CONST) { i += (int64_t)op.in[0].off - 1; break; }
        next = (uint32_t)op.in[0].off;
        i = ops.size(); branched = true;
        break;
      }
      case CPUI_CALL: next = (uint32_t)op.in[0].off; i = ops.size(); branched = true; break;
      case CPUI_BRANCHIND: case CPUI_CALLIND: case CPUI_RETURN:
        next = (uint32_t)get(op.in[0]); i = ops.size(); branched = true; break;
      case CPUI_CALLOTHER:
        if (callOther(op, next)) { i = ops.size(); branched = true; }
        break;
      default: {
        if (!op.beh) { halted = true; haltReason = "unsupported p-code op " + std::to_string(op.opc); return false; }
        uint64_t r;
        if (op.in.size() == 1) r = op.beh->evaluateUnary(op.out.size, op.in[0].size, get(op.in[0]));
        else r = op.beh->evaluateBinary(op.out.size, op.in[0].size, get(op.in[0]), get(op.in[1]));
        put(op.out, r);
      }
    }
    if (halted) return false;
  }
  syncTimerOut();
  // Instructions such as MOV{cond} PC,Rs or LD.W PC,... write PC as data.
  if (!branched && r32(offR0 + 4 * 15) != pc) next = r32(offR0 + 4 * 15);
  pc = next;

  advance(1);
  if (pc == idleLoopPc && lastCompare && lastCount < lastCompare && !bus.anyIrqPending())
    advance(lastCompare - lastCount);       // nothing to run until the next tick
  return true;
}

void Cpu::advance(uint64_t n) {
  cycles += n;
  uint32_t cmp = lastCompare;
  if (cmp && lastCount < cmp && lastCount + n >= cmp) {
    bus.setIrqLine(0, true);                 // COUNT == COMPARE: raise, COUNT restarts at 0
    lastCount = (uint32_t)(lastCount + n - cmp);
  } else {
    lastCount += (uint32_t)n;
  }
}

void Cpu::dumpHistory(int n) const {
  for (int i = n; i > 0; i--) {
    const Hist &h = hist[(histPos - i) & 255];
    fprintf(stderr, "  %08x sp=%08x sr=%08x\n", h.pc, h.sp, h.sr);
  }
}
