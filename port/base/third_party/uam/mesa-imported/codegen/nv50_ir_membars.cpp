#include "nv50_ir.h"

#include <unordered_map>
#include <vector>

namespace nv50_ir {

namespace {

enum { SHARED_READ = 1, SHARED_WRITE = 2, OTHER_READ = 4, OTHER_WRITE = 8, SHARED = SHARED_READ | SHARED_WRITE, OTHER = OTHER_READ | OTHER_WRITE, WRITES = SHARED_WRITE | OTHER_WRITE };

int
touched(const Instruction *i)
{
   const DataFile file = i->srcExists(0) ? i->src(0).getFile() : FILE_NULL;
   const int all = file == FILE_MEMORY_SHARED ? SHARED : OTHER;
   switch (i->op) {
   case OP_LOAD:
      return file == FILE_MEMORY_SHARED || file == FILE_MEMORY_GLOBAL ? all & ~WRITES : 0;
   case OP_STORE:
      return file == FILE_MEMORY_SHARED || file == FILE_MEMORY_GLOBAL ? all & WRITES : 0;
   case OP_SULDB:
   case OP_SULDP:
      return OTHER_READ;
   case OP_SUSTB:
   case OP_SUSTP:
      return OTHER_WRITE;
   case OP_ATOM:
   case OP_CCTL:
   case OP_SUREDB:
   case OP_SUREDP:
      return all;
   default:
      return 0;
   }
}

bool
crosses(int before, int after)
{
   return ((before & SHARED_WRITE) && (after & SHARED)) || ((before & OTHER_WRITE) && (after & OTHER));
}

int writesOver(int read) { return (read & SHARED_READ ? SHARED_WRITE : 0) | (read & OTHER_READ ? OTHER_WRITE : 0); }

bool
uses(const Instruction *load, const Instruction *i)
{
   for (int d = 0; load->defExists(d); ++d) {
      for (int s = 0; i->srcExists(s); ++s)
         if (load->getDef(d)->interfers(i->getSrc(s)))
            return true;
      for (int o = 0; i->defExists(o); ++o)
         if (load->getDef(d)->interfers(i->getDef(o)))
            return true;
   }
   return false;
}

class Membars
{
public:
   explicit Membars(Function *);
   void drop();

private:
   typedef std::vector<std::vector<int> > Links;

   std::vector<int> spread(const Links &from, bool forwards) const;
   static int until(const Instruction *, bool forwards, bool &open);
   static bool overtaken(const Instruction *load, const Instruction *membar);
   bool needed(int block, const Instruction *membar) const;

   Function *func;
   std::vector<BasicBlock *> blocks;
   Links next, prev;
};

Membars::Membars(Function *func) : func(func)
{
   std::unordered_map<const BasicBlock *, int> numbers;
   for (ArrayList::Iterator bi = func->allBBlocks.iterator(); !bi.end(); bi.next()) {
      BasicBlock *bb = reinterpret_cast<BasicBlock *>(bi.get());
      numbers[bb] = int(blocks.size());
      blocks.push_back(bb);
   }
   next.resize(blocks.size()), prev.resize(blocks.size());
   for (size_t b = 0; b < blocks.size(); ++b)
      for (Graph::EdgeIterator ei = blocks[b]->cfg.outgoing(); !ei.end(); ei.next()) {
         const int to = numbers.at(BasicBlock::get(ei.getNode()));
         next[b].push_back(to), prev[to].push_back(int(b));
      }
}

int
Membars::until(const Instruction *i, bool forwards, bool &open)
{
   int mask = 0;
   for (; i && i->op != OP_MEMBAR; i = forwards ? i->next : i->prev)
      mask |= touched(i);
   open = !i;
   return mask;
}

std::vector<int>
Membars::spread(const Links &from, bool forwards) const
{
   std::vector<int> own(blocks.size()), through(blocks.size()), reached(blocks.size(), 0);
   for (size_t b = 0; b < blocks.size(); ++b) {
      bool open;
      own[b] = until(forwards ? blocks[b]->getFirst() : blocks[b]->getExit(), forwards, open);
      through[b] = open ? ~0 : 0;
   }
   for (bool changed = true; changed;) {
      changed = false;
      for (size_t b = 0; b < blocks.size(); ++b) {
         int mask = 0;
         for (int other : from[b])
            mask |= own[other] | (reached[other] & through[other]);
         changed = changed || mask != reached[b];
         reached[b] = mask;
      }
   }
   return reached;
}

bool
Membars::overtaken(const Instruction *load, const Instruction *membar)
{
   bool past = false;
   for (const Instruction *i = load->next; i; i = i->next) {
      if (i == membar) {
         past = true;
         continue;
      }
      if (i->op == OP_MEMBAR || uses(load, i))
         return false;
      if (past && (touched(i) & writesOver(touched(load))))
         return true;
   }
   return false;
}

bool
Membars::needed(int block, const Instruction *membar) const
{
   bool open;
   int before = until(membar->prev, false, open);
   if (open)
      before |= spread(prev, false)[block];
   int after = until(membar->next, true, open);
   if (open)
      after |= spread(next, true)[block];
   if (crosses(before, after))
      return true;
   for (const Instruction *i = membar->prev; i && i->op != OP_MEMBAR; i = i->prev)
      if (writesOver(touched(i)) && overtaken(i, membar))
         return true;
   return false;
}

void
Membars::drop()
{
   for (size_t b = 0; b < blocks.size(); ++b)
      for (Instruction *i = blocks[b]->getFirst(), *then; i; i = then) {
         then = i->next;
         if (i->op == OP_MEMBAR && i->subOp == NV50_IR_SUBOP_MEMBAR(M, CTA) && !i->join && !needed(int(b), i))
            delete_Instruction(func->getProgram(), i);
      }
}

}

void
dropSpareMembars(Program *prog)
{
   for (ArrayList::Iterator it = prog->allFuncs.iterator(); !it.end(); it.next())
      Membars(reinterpret_cast<Function *>(it.get())).drop();
}

}
