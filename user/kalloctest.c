// Page allocator tests: per-CPU free lists, stealing, and
// reference counts.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "user/testlib.h"

#define PGSIZE 4096
#define NCHILD 4

// Allocate and free memory in a loop on several CPUs at once.
static void
churn(int rounds, int pages)
{
  for(int r = 0; r < rounds; r++){
    char *p = sbrk(pages * PGSIZE);
    if(p == (char*)-1)
      exit(1);
    for(int i = 0; i < pages; i++)
      p[i * PGSIZE] = r;
    sbrk(-pages * PGSIZE);
  }
}

// Parallel allocation; reports spin counts on the kmem locks.
static void
parallel(char *s)
{
  lockstat("kmem", 1);
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      churn(200, 32);
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "children");
  // Contention is reported, not asserted: under QEMU a lock holder
  // can be descheduled by the host, which inflates spin counts.
  printf("[kmem spins: %d] ", lockstat("kmem", 0));
}

// One process takes nearly all memory and frees it on its CPU;
// others must still be able to allocate by stealing.
static void
steal(char *s)
{
  int n = freemem() * 9 / 10;
  char *p = sbrk(n * PGSIZE);
  for(int i = 0; i < n; i++)
    p[i * PGSIZE] = 1;
  sbrk(-n * PGSIZE);
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      int m = n / (NCHILD + 1);
      char *q = sbrk(m * PGSIZE);
      for(int j = 0; j < m; j++)
        q[j * PGSIZE] = 2;
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "children could allocate");
}

static void
conserve(char *s)
{
  int before = freemem();
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      churn(50, 64);
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "children");
  CHECK(freemem() == before, "every page returned");
}

// Run out of memory completely, then recover.
static void
exhaust(char *s)
{
  int before = freemem();
  if(fork() == 0){
    for(;;){
      char *p = sbrk(PGSIZE);
      if(p == (char*)-1)
        exit(0);
      *p = 1;                   // dies here once memory is gone
    }
  }
  wait(0);
  CHECK(freemem() == before, "memory recovered after exhaustion");
}

static void
forkstorm(char *s)
{
  sbrk(64 * PGSIZE);
  int before = freemem();
  for(int r = 0; r < 20; r++){
    for(int i = 0; i < 8; i++){
      if(fork() == 0){
        char *p = sbrk(0) - 64 * PGSIZE;
        p[(i * 8) * PGSIZE] = i;
        exit(0);
      }
    }
    CHECK(waitall(8) == 8, "children");
  }
  CHECK(freemem() == before, "no pages leaked by fork/exit");
}

// Pipes allocate and free kernel pages.
static void
pipes(char *s)
{
  int before = freemem();
  for(int i = 0; i < 200; i++){
    int fds[2];
    CHECK(pipe(fds) == 0, "pipe");
    write(fds[1], "x", 1);
    close(fds[0]);
    close(fds[1]);
  }
  CHECK(freemem() == before, "pipe buffers freed");
}

struct test tests[] = {
  { parallel, "parallel" },
  { steal, "steal" },
  { conserve, "conserve" },
  { exhaust, "exhaust" },
  { forkstorm, "forkstorm" },
  { pipes, "pipes" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("kalloctest", tests, argc, argv);
}
