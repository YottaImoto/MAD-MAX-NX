#include "nv50_ir.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nv50_ir {

namespace {

typedef std::vector<std::vector<int> > Links;

class Table
{
public:
   explicit Table(size_t count) : width((count + 63) / 64), words(count * width) {}
   bool has(size_t row, size_t column) const { return words[row * width + column / 64] >> column % 64 & 1; }
   void add(size_t row, size_t column) { words[row * width + column / 64] |= 1ull << column % 64; }
   void fill(size_t row) { std::fill_n(&words[row * width], width, ~0ull); }
   bool narrow(size_t row, const std::vector<int> &others);

private:
   size_t width;
   std::vector<uint64_t> words;
};

bool
Table::narrow(size_t row, const std::vector<int> &others)
{
   bool changed = false;
   for (size_t w = 0; w < width; ++w) {
      uint64_t all = ~0ull;
      for (int other : others)
         all &= words[other * width + w];
      if (w == row / 64)
         all |= 1ull << row % 64;
      changed = changed || words[row * width + w] != all;
      words[row * width + w] = all;
   }
   return changed;
}

class Barriers
{
public:
   explicit Barriers(Function *);
   bool whole();

private:
   void number(Function *);
   void controls();
   void choices();
   void merges();
   void spread();
   bool mixes(const Instruction *) const;
   bool reads(const Instruction *) const;
   bool calm(const Instruction *) const;
   bool parted(int fork) const;
   bool divided(int block) const;
   int open(int fork) const;
   int meeting(int fork) const;
   bool mend(int fork);
   void owners(int block, std::vector<bool> &seen) const;

   std::vector<BasicBlock *> blocks;
   std::unordered_map<const BasicBlock *, int> numbers;
   Links next, prev, owner, choice, merge;
   std::unordered_set<const Value *> mixed;
   Table before;
   bool paints;
   const uint16_t *sides;
};

bool waits(const Instruction *i) { return i->op == OP_BAR && i->subOp == NV50_IR_SUBOP_BAR_SYNC; }
bool stores(const Instruction *i, DataFile file) { return (i->op == OP_STORE || i->op == OP_ATOM) && i->src(0).getFile() == file; }

int
place(Value *value, int depth = 0)
{
   const Instruction *i = value && value->asLValue() ? value->getInsn() : NULL;
   if (!i || depth > 8 || (i->op != OP_ADD && i->op != OP_MOV && i->op != OP_LOAD && i->op != OP_AND))
      return -1;
   for (int s = 0; i->srcExists(s); ++s)
      if (i->src(s).getFile() == FILE_MEMORY_CONST && typeSizeof(i->dType) == 8)
         return i->getSrc(s)->reg.fileIndex << 16 | i->getSrc(s)->reg.data.offset;
   for (int s = 0; i->srcExists(s); ++s) {
      const int found = i->getSrc(s)->reg.size == 8 ? place(i->getSrc(s), depth + 1) : -1;
      if (found >= 0)
         return found;
   }
   return -1;
}

struct Span
{
   uint64_t low, high;
};

const Span ANYWHERE = { 0, 0xFFFFFFFF };

Span kept(uint64_t low, uint64_t high) { return high <= ANYWHERE.high ? Span{ low, high } : ANYWHERE; }

Span spanOf(Value *, const uint16_t *sides, int depth = 0);

Span
half(Span whole, bool upper)
{
   if (whole.high < 0x10000)
      return upper ? Span{ 0, 0 } : whole;
   return Span{ 0, 0xFFFF };
}

Span
xmadSpan(const Instruction *i, const uint16_t *sides, int depth)
{
   const int known = NV50_IR_SUBOP_XMAD_PSL | NV50_IR_SUBOP_XMAD_H1(0) | NV50_IR_SUBOP_XMAD_H1(1);
   if (i->subOp & ~known || isSignedType(i->sType))
      return ANYWHERE;
   const Span a = half(spanOf(i->getSrc(0), sides, depth), i->subOp & NV50_IR_SUBOP_XMAD_H1(0));
   const Span b = half(spanOf(i->getSrc(1), sides, depth), i->subOp & NV50_IR_SUBOP_XMAD_H1(1));
   const Span c = spanOf(i->getSrc(2), sides, depth);
   const int shift = i->subOp & NV50_IR_SUBOP_XMAD_PSL ? 16 : 0;
   return kept((a.low * b.low << shift) + c.low, (a.high * b.high << shift) + c.high);
}

Span
extbfSpan(const Instruction *i, const uint16_t *sides, int depth)
{
   const Span a = spanOf(i->getSrc(0), sides, depth), field = spanOf(i->getSrc(1), sides, depth);
   const uint64_t width = field.low >> 8 & 0xFF;
   if (field.low != field.high || field.low & 0xFF || !width || width > 32)
      return ANYWHERE;
   return a.high < 1ull << (width - isSignedType(i->dType)) ? a : ANYWHERE;
}

Span
shladdSpan(const Instruction *i, const uint16_t *sides, int depth)
{
   const Span a = spanOf(i->getSrc(0), sides, depth), shift = spanOf(i->getSrc(1), sides, depth);
   if (shift.low != shift.high || shift.low > 31 || i->src(0).mod != Modifier(0))
      return ANYWHERE;
   if (i->src(2).mod == Modifier(NV50_IR_MOD_NEG) && i->getSrc(2) == i->getSrc(0))
      return kept((a.low << shift.low) - a.low, (a.high << shift.low) - a.high);
   if (i->src(2).mod != Modifier(0))
      return ANYWHERE;
   const Span c = spanOf(i->getSrc(2), sides, depth);
   return kept((a.low << shift.low) + c.low, (a.high << shift.low) + c.high);
}

bool
plain(const Instruction *i)
{
   for (int s = 0; i->srcExists(s); ++s)
      if (i->src(s).mod != Modifier(0))
         return false;
   return true;
}

Span
spanOf(Value *value, const uint16_t *sides, int depth)
{
   if (value->asImm())
      return Span{ value->reg.data.u32, value->reg.data.u32 };
   const Instruction *i = value->asLValue() && value->reg.size == 4 ? value->getInsn() : NULL;
   if (!i || ++depth > 12 || i->isPredicated() || i->saturate || isFloatType(i->dType))
      return ANYWHERE;
   if (i->op == OP_SHLADD)
      return shladdSpan(i, sides, depth);
   if (!plain(i))
      return ANYWHERE;
   switch (i->op) {
   case OP_RDSV: {
      const auto &sv = i->getSrc(0)->reg.data.sv;
      return sv.sv == SV_TID && sides[sv.index] ? Span{ 0, sides[sv.index] - 1u } : ANYWHERE;
   }
   case OP_MOV:
      return spanOf(i->getSrc(0), sides, depth);
   case OP_ADD: {
      const Span a = spanOf(i->getSrc(0), sides, depth), b = spanOf(i->getSrc(1), sides, depth);
      return kept(a.low + b.low, a.high + b.high);
   }
   case OP_SHL: {
      const Span a = spanOf(i->getSrc(0), sides, depth), b = spanOf(i->getSrc(1), sides, depth);
      return b.high < 32 ? kept(a.low << b.low, a.high << b.high) : ANYWHERE;
   }
   case OP_AND:
      return Span{ 0, std::min(spanOf(i->getSrc(0), sides, depth).high, spanOf(i->getSrc(1), sides, depth).high) };
   case OP_EXTBF:
      return extbfSpan(i, sides, depth);
   case OP_XMAD:
      return xmadSpan(i, sides, depth);
   default:
      return ANYWHERE;
   }
}

Span
sharedSpan(const Instruction *i, const uint16_t *sides)
{
   const Span at = i->src(0).isIndirect(0) ? spanOf(i->getIndirect(0, 0), sides) : Span{ 0, 0 };
   const uint64_t base = uint32_t(i->getSrc(0)->reg.data.offset);
   return kept(at.low + base, at.high + base + typeSizeof(i->dType) - 1);
}

bool
meet(const Instruction *a, const Instruction *b, const uint16_t *sides)
{
   const Span one = sharedSpan(a, sides), two = sharedSpan(b, sides);
   return one.low <= two.high && two.low <= one.high;
}

int buffer(const Instruction *i) { return i->src(0).isIndirect(0) ? place(i->getIndirect(0, 0)) : -1; }

bool
touches(const Instruction *i, int wanted)
{
   if (!stores(i, FILE_MEMORY_GLOBAL))
      return false;
   const int own = buffer(i);
   return own < 0 || wanted < 0 || own == wanted;
}

bool
holds(const BasicBlock *bb)
{
   for (const Instruction *i = bb->getFirst(); i; i = i->next)
      if (waits(i))
         return true;
   return false;
}

Table
passed(const Links &from)
{
   Table table(from.size());
   for (size_t k = 0; k < from.size(); ++k)
      if (from[k].empty())
         table.add(k, k);
      else
         table.fill(k);
   for (bool changed = true; changed;) {
      changed = false;
      for (size_t k = 0; k < from.size(); ++k)
         if (!from[k].empty() && table.narrow(k, from[k]))
            changed = true;
   }
   return table;
}

Barriers::Barriers(Function *func) : before(0), paints(false), sides(func->getProgram()->driver->prop.cp.numThreads)
{
   number(func);
   before = passed(prev);
   controls();
   choices();
   merges();
   spread();
}

void
Barriers::number(Function *func)
{
   for (ArrayList::Iterator it = func->allBBlocks.iterator(); !it.end(); it.next()) {
      BasicBlock *bb = reinterpret_cast<BasicBlock *>(it.get());
      if (bb != BasicBlock::get(func->cfg.getRoot()) && !bb->cfg.incidentCount())
         continue;
      numbers[bb] = int(blocks.size());
      blocks.push_back(bb);
   }
   next.resize(blocks.size());
   prev.resize(blocks.size());
   for (size_t k = 0; k < blocks.size(); ++k) {
      for (Graph::EdgeIterator ei = blocks[k]->cfg.outgoing(); !ei.end(); ei.next()) {
         const int to = numbers.at(BasicBlock::get(ei.getNode()));
         next[k].push_back(to);
         prev[to].push_back(int(k));
      }
      for (const Instruction *i = blocks[k]->getFirst(); i; i = i->next)
         paints = paints || i->op == OP_SUSTB || i->op == OP_SUSTP || i->op == OP_SUREDB || i->op == OP_SUREDP;
   }
}

void
Barriers::controls()
{
   const Table after = passed(next);
   owner.resize(blocks.size());
   for (size_t fork = 0; fork < blocks.size(); ++fork) {
      if (next[fork].size() < 2)
         continue;
      for (size_t b = 0; b < blocks.size(); ++b) {
         if (after.has(fork, b) && b != fork)
            continue;
         for (int to : next[fork])
            if (after.has(to, b)) {
               owner[b].push_back(int(fork));
               break;
            }
      }
   }
}

void
Barriers::owners(int block, std::vector<bool> &seen) const
{
   for (int fork : owner[block]) {
      if (seen[fork])
         continue;
      seen[fork] = true;
      owners(fork, seen);
   }
}

void
Barriers::choices()
{
   choice.resize(blocks.size());
   for (size_t b = 0; b < blocks.size(); ++b) {
      if (prev[b].size() < 2)
         continue;
      int top = -1;
      for (size_t k = 0; k < blocks.size(); ++k)
         if (k != b && before.has(b, k) && (top < 0 || before.has(k, top)))
            top = int(k);
      std::vector<bool> seen(blocks.size(), false);
      for (int from : prev[b]) {
         if (next[from].size() > 1)
            seen[from] = true;
         owners(from, seen);
      }
      for (size_t fork = 0; fork < blocks.size(); ++fork)
         if (seen[fork] && (top < 0 || before.has(fork, top)))
            choice[b].push_back(int(fork));
   }
}

void
Barriers::merges()
{
   merge.resize(blocks.size());
   for (size_t from = 0; from < blocks.size(); ++from)
      for (const Instruction *i = blocks[from]->getFirst(); i; i = i->next) {
         if (i->op != OP_JOINAT && i->op != OP_PREBREAK && i->op != OP_PRECONT)
            continue;
         const int to = numbers.at(i->asFlow()->target.bb);
         for (size_t fork = 0; fork < blocks.size(); ++fork)
            if (next[fork].size() > 1 && before.has(fork, from))
               merge[fork].push_back(to);
      }
}

bool
Barriers::parted(int fork) const
{
   for (const Instruction *i = blocks[fork]->getExit(); i && i->asFlow(); i = i->prev)
      if (i->isPredicated())
         return mixed.count(i->getPredicate()) != 0;
   return true;
}

bool
Barriers::divided(int block) const
{
   for (int fork : choice[block])
      if (parted(fork))
         return true;
   return false;
}

bool
Barriers::calm(const Instruction *load) const
{
   const bool shared = load->src(0).getFile() == FILE_MEMORY_SHARED;
   const int wanted = shared ? -1 : buffer(load);
   for (int way = 0; way < 2; ++way) {
      const Links &links = way ? prev : next;
      std::vector<bool> seen(blocks.size(), false);
      std::vector<int> work;
      const Instruction *i = way ? load->prev : load->next;
      for (int b = numbers.at(load->bb);;) {
         while (i && !waits(i)) {
            if (shared ? stores(i, FILE_MEMORY_SHARED) && meet(load, i, sides) : touches(i, wanted))
               return false;
            i = way ? i->prev : i->next;
         }
         if (!i)
            work.insert(work.end(), links[b].begin(), links[b].end());
         while (!work.empty() && seen[work.back()])
            work.pop_back();
         if (work.empty())
            break;
         b = work.back();
         work.pop_back();
         seen[b] = true;
         i = way ? blocks[b]->getExit() : blocks[b]->getFirst();
      }
   }
   return true;
}

bool
Barriers::reads(const Instruction *i) const
{
   for (int s = 0; i->srcExists(s); ++s) {
      if (mixed.count(i->getSrc(s)))
         return true;
      for (int d = 0; d < 2; ++d)
         if (i->src(s).isIndirect(d) && mixed.count(i->getIndirect(s, d)))
            return true;
   }
   return false;
}

bool
Barriers::mixes(const Instruction *i) const
{
   if (reads(i) || (i->isPredicated() && mixed.count(i->getPredicate())))
      return true;
   switch (i->op) {
   case OP_RDSV: {
      const SVSemantic sv = i->getSrc(0)->reg.data.sv.sv;
      return sv != SV_CTAID && sv != SV_NTID && sv != SV_NCTAID && sv != SV_GRIDID;
   }
   case OP_LOAD:
      if (i->src(0).getFile() == FILE_MEMORY_SHARED || i->src(0).getFile() == FILE_MEMORY_GLOBAL)
         return !calm(i);
      return i->src(0).getFile() != FILE_MEMORY_CONST;
   case OP_PHI:
      return divided(numbers.at(i->bb));
   case OP_SULDB:
   case OP_SULDP:
      return paints;
   case OP_VOTE:
   case OP_SHFL:
   case OP_ATOM:
   case OP_SUREDB:
   case OP_SUREDP:
   case OP_QUADOP:
   case OP_DFDX:
   case OP_DFDY:
   case OP_PIXLD:
   case OP_CALL:
      return true;
   default:
      return false;
   }
}

void
Barriers::spread()
{
   for (bool changed = true; changed;) {
      changed = false;
      for (BasicBlock *bb : blocks)
         for (const Instruction *i = bb->getFirst(); i; i = i->next) {
            if (!i->defExists(0) || mixed.count(i->getDef(0)) || !mixes(i))
               continue;
            for (int d = 0; i->defExists(d); ++d)
               mixed.insert(i->getDef(d));
            changed = true;
         }
   }
}

int
Barriers::open(int fork) const
{
   std::vector<bool> seen(blocks.size(), false);
   for (int to : merge[fork])
      seen[to] = true;
   std::vector<int> work(next[fork]);
   while (!work.empty()) {
      const int b = work.back();
      work.pop_back();
      if (seen[b])
         continue;
      seen[b] = true;
      if (holds(blocks[b]))
         return b;
      work.insert(work.end(), next[b].begin(), next[b].end());
   }
   return -1;
}

int
Barriers::meeting(int fork) const
{
   for (size_t b = 0; b < blocks.size(); ++b) {
      if (int(b) == fork || prev[b].size() < 2 || !before.has(b, fork))
         continue;
      bool own = true;
      for (size_t other = 0; own && other < blocks.size(); ++other)
         own = int(other) == fork || other == b || !before.has(b, other) || before.has(fork, other);
      if (own)
         return int(b);
   }
   return -1;
}

bool
Barriers::mend(int fork)
{
   const int to = meeting(fork);
   if (to < 0 || blocks[fork]->joinAt || (blocks[to]->getEntry() && blocks[to]->getEntry()->op == OP_JOIN))
      return false;
   Function *func = blocks[fork]->getFunction();
   FlowInstruction *join = new_FlowInstruction(func, OP_JOIN, NULL);
   join->fixed = 1;
   blocks[to]->insertHead(join);
   blocks[fork]->joinAt = new_FlowInstruction(func, OP_JOINAT, blocks[to]);
   blocks[fork]->insertBefore(blocks[fork]->getExit(), blocks[fork]->joinAt);
   for (size_t inner = 0; inner < blocks.size(); ++inner)
      if (next[inner].size() > 1 && before.has(inner, fork))
         merge[inner].push_back(to);
   return open(fork) < 0;
}

bool
Barriers::whole()
{
   bool any = false;
   for (size_t b = 0; b < blocks.size(); ++b) {
      if (!holds(blocks[b]))
         continue;
      any = true;
      std::vector<bool> seen(blocks.size(), false);
      owners(int(b), seen);
      for (size_t fork = 0; fork < blocks.size(); ++fork)
         if (seen[fork] && parted(int(fork))) {
            ERROR("barrier() in BB:%i waits for threads the branch in BB:%i may send elsewhere\n", blocks[b]->getId(), blocks[fork]->getId());
            return false;
         }
   }
   for (size_t fork = 0; any && fork < blocks.size(); ++fork) {
      if (next[fork].size() < 2 || !parted(int(fork)))
         continue;
      const int b = open(int(fork));
      if (b >= 0 && !mend(int(fork))) {
         ERROR("barrier() in BB:%i comes before the threads the branch in BB:%i parted meet again\n", blocks[b]->getId(), blocks[fork]->getId());
         return false;
      }
   }
   return true;
}

}

bool
barriersWhole(Program *prog)
{
   if (prog->getType() != Program::TYPE_COMPUTE)
      return true;
   for (ArrayList::Iterator it = prog->allFuncs.iterator(); !it.end(); it.next()) {
      Function *func = reinterpret_cast<Function *>(it.get());
      bool any = false;
      for (ArrayList::Iterator bi = func->allBBlocks.iterator(); !bi.end(); bi.next())
         any = any || holds(reinterpret_cast<BasicBlock *>(bi.get()));
      if (any && !Barriers(func).whole())
         return false;
   }
   return true;
}

}
