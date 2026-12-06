// Mutual exclusion spin locks.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "proc.h"
#include "defs.h"

void
initlock(struct spinlock *lk, char *name)
{
  lk->name = name;
  lk->locked = 0;
  lk->cpu = 0;
  lk->nacquire = 0;
  lk->nspin = 0;
}

// Acquire the lock.
// Loops (spins) until the lock is acquired.
void
acquire(struct spinlock *lk)
{
  push_off(); // disable interrupts to avoid deadlock.
  if(holding(lk))
    panic("acquire");

  // On RISC-V, sync_lock_test_and_set turns into an atomic swap:
  //   a5 = 1
  //   s1 = &lk->locked
  //   amoswap.w.aq a5, a5, (s1)
  __atomic_fetch_add(&lk->nacquire, 1, __ATOMIC_RELAXED);
  while(__sync_lock_test_and_set(&lk->locked, 1) != 0)
    __atomic_fetch_add(&lk->nspin, 1, __ATOMIC_RELAXED);

  // Tell the C compiler and the processor to not move loads or stores
  // past this point, to ensure that the critical section's memory
  // references happen strictly after the lock is acquired.
  // On RISC-V, this emits a fence instruction.
  __sync_synchronize();

  // Record info about lock acquisition for holding() and debugging.
  lk->cpu = mycpu();
}

// Release the lock.
void
release(struct spinlock *lk)
{
  if(!holding(lk))
    panic("release");

  lk->cpu = 0;

  // Tell the C compiler and the CPU to not move loads or stores
  // past this point, to ensure that all the stores in the critical
  // section are visible to other CPUs before the lock is released,
  // and that loads in the critical section occur strictly before
  // the lock is released.
  // On RISC-V, this emits a fence instruction.
  __sync_synchronize();

  // Release the lock, equivalent to lk->locked = 0.
  // This code doesn't use a C assignment, since the C standard
  // implies that an assignment might be implemented with
  // multiple store instructions.
  // On RISC-V, sync_lock_release turns into an atomic swap:
  //   s1 = &lk->locked
  //   amoswap.w zero, zero, (s1)
  __sync_lock_release(&lk->locked);

  pop_off();
}

// Check whether this cpu is holding the lock.
// Interrupts must be off.
int
holding(struct spinlock *lk)
{
  int r;
  r = (lk->locked && lk->cpu == mycpu());
  return r;
}

// push_off/pop_off are like intr_off()/intr_on() except that they are matched:
// it takes two pop_off()s to undo two push_off()s.  Also, if interrupts
// are initially off, then push_off, pop_off leaves them off.

void
push_off(void)
{
  int old = intr_get();

  if(mycpu()->noff == 0){
    intr_off();
    mycpu()->intena = old;
  }
  mycpu()->noff += 1;
}

void
pop_off(void)
{
  struct cpu *c = mycpu();
  if(intr_get())
    panic("pop_off - interruptible");
  if(c->noff < 1)
    panic("pop_off");
  c->noff -= 1;
  if(c->noff == 0 && c->intena)
    intr_on();
}

// Lock contention statistics.
//
// Only long-lived locks that are interesting for scalability
// (allocator and buffer cache) register here. Locks embedded in
// objects that get freed, such as pipes, must not register.

static struct spinlock *statlocks[NLOCKSTAT];
static int nstatlocks;
static struct spinlock statlock;

void
lockstat_register(struct spinlock *lk)
{
  static int first = 1;

  if(first){
    initlock(&statlock, "lockstat");
    first = 0;
  }
  acquire(&statlock);
  if(nstatlocks < NLOCKSTAT)
    statlocks[nstatlocks++] = lk;
  release(&statlock);
}

static int
hasprefix(char *s, char *prefix)
{
  while(*prefix){
    if(*s++ != *prefix++)
      return 0;
  }
  return 1;
}

// Print acquire/spin counts for registered locks whose name
// starts with prefix and return the total spin count.
// If reset is set, the counters are cleared instead of printed.
uint64
lockstat(char *prefix, int reset)
{
  uint64 total = 0;

  acquire(&statlock);
  for(int i = 0; i < nstatlocks; i++){
    struct spinlock *lk = statlocks[i];
    if(!hasprefix(lk->name, prefix))
      continue;
    uint64 na = __atomic_load_n(&lk->nacquire, __ATOMIC_RELAXED);
    uint64 ns = __atomic_load_n(&lk->nspin, __ATOMIC_RELAXED);
    if(na > 0 && !reset)
      printf("lock: %s: #acquire %ld #spin %ld\n", lk->name, na, ns);
    total += ns;
    if(reset){
      __atomic_store_n(&lk->nacquire, 0, __ATOMIC_RELAXED);
      __atomic_store_n(&lk->nspin, 0, __ATOMIC_RELAXED);
    }
  }
  release(&statlock);
  return total;
}
