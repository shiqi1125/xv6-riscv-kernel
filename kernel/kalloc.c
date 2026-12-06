// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.
//
// Each CPU keeps its own free list protected by its own lock,
// so allocation on different CPUs does not contend. A CPU whose
// list runs dry steals a batch of pages from another CPU.
//
// Every physical page also carries a reference count so that
// copy-on-write fork and shared mappings can map the same page
// into several page tables. kfree() drops a reference and only
// returns the page to a free list when the count reaches zero.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

#define STEAL_BATCH 64

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct kmem {
  struct spinlock lock;
  struct run *freelist;
  int nfree;
  char name[8];
};

static struct kmem kmem[NCPU];

// Reference counts, indexed by physical page number above KERNBASE.
static int pgref[(PHYSTOP - KERNBASE) / PGSIZE];

#define PGIDX(pa) (((uint64)(pa) - KERNBASE) / PGSIZE)

static void
checkpa(void *pa, char *who)
{
  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic(who);
}

void
kinit()
{
  for(int i = 0; i < NCPU; i++){
    struct kmem *km = &kmem[i];
    safestrcpy(km->name, "kmem0", sizeof(km->name));
    km->name[4] = '0' + i;
    initlock(&km->lock, km->name);
    lockstat_register(&km->lock);
  }
  // All free memory starts on the booting CPU's list; other CPUs
  // steal from it on demand.
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE){
    pgref[PGIDX(p)] = 1;
    kfree(p);
  }
}

// Take one more reference to an allocated page.
void
krefinc(void *pa)
{
  checkpa(pa, "krefinc");
  if(__atomic_fetch_add(&pgref[PGIDX(pa)], 1, __ATOMIC_ACQ_REL) <= 0)
    panic("krefinc: free page");
}

// Current number of references to an allocated page.
int
krefcount(void *pa)
{
  checkpa(pa, "krefcount");
  return __atomic_load_n(&pgref[PGIDX(pa)], __ATOMIC_ACQUIRE);
}

// Drop a reference to the page of physical memory pointed at by pa.
// When the last reference goes away the page is put on the current
// CPU's free list.
void
kfree(void *pa)
{
  struct run *r;
  struct kmem *km;

  checkpa(pa, "kfree");

  int left = __atomic_sub_fetch(&pgref[PGIDX(pa)], 1, __ATOMIC_ACQ_REL);
  if(left < 0)
    panic("kfree: double free");
  if(left > 0)
    return;

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  push_off();
  km = &kmem[cpuid()];
  acquire(&km->lock);
  r->next = km->freelist;
  km->freelist = r;
  km->nfree++;
  release(&km->lock);
  pop_off();
}

// Move up to STEAL_BATCH pages from another CPU's list.
// Returns a private chain of pages, or 0 if every list is empty.
// Never holds two kmem locks at once, so two CPUs stealing from
// each other cannot deadlock.
static struct run*
steal(int self, int *count)
{
  struct run *chain = 0;

  *count = 0;
  for(int i = 1; i < NCPU && chain == 0; i++){
    struct kmem *victim = &kmem[(self + i) % NCPU];
    acquire(&victim->lock);
    int take = victim->nfree / 2;
    if(take == 0 && victim->nfree > 0)
      take = 1;
    if(take > STEAL_BATCH)
      take = STEAL_BATCH;
    while(take-- > 0){
      struct run *r = victim->freelist;
      victim->freelist = r->next;
      victim->nfree--;
      r->next = chain;
      chain = r;
      (*count)++;
    }
    release(&victim->lock);
  }
  return chain;
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;
  struct kmem *km;

  push_off();
  int id = cpuid();
  km = &kmem[id];

  acquire(&km->lock);
  r = km->freelist;
  if(r){
    km->freelist = r->next;
    km->nfree--;
  }
  release(&km->lock);

  if(r == 0){
    int n;
    struct run *chain = steal(id, &n);
    if(chain){
      r = chain;
      chain = chain->next;
      n--;
      if(chain){
        // keep the rest of the batch locally.
        struct run *tail = chain;
        while(tail->next)
          tail = tail->next;
        acquire(&km->lock);
        tail->next = km->freelist;
        km->freelist = chain;
        km->nfree += n;
        release(&km->lock);
      }
    }
  }
  pop_off();

  if(r){
    if(__atomic_exchange_n(&pgref[PGIDX(r)], 1, __ATOMIC_ACQ_REL) != 0)
      panic("kalloc: page in use");
    memset((char*)r, 5, PGSIZE); // fill with junk
  }
  return (void*)r;
}

// Number of free pages across all CPUs. Used by tests to
// detect leaks.
uint64
kfreepages(void)
{
  uint64 n = 0;
  for(int i = 0; i < NCPU; i++){
    acquire(&kmem[i].lock);
    n += kmem[i].nfree;
    release(&kmem[i].lock);
  }
  return n;
}
