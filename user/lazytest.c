// Lazy heap allocation tests.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "user/testlib.h"

#define PGSIZE 4096
#define MB (1024 * 1024)

// Reserving a large heap costs nothing until it is touched.
static void
sparse(char *s)
{
  int before = freemem();
  char *p = sbrk(64 * MB);
  CHECK(p != (char*)-1, "sbrk 64MB");
  CHECK(freemem() >= before - 4, "sbrk did not allocate pages");
  for(int i = 0; i < 64; i++)
    p[i * MB] = i;
  for(int i = 0; i < 64; i++)
    CHECK(p[i * MB] == i, "sparse data");
  CHECK(before - freemem() < 200, "only touched pages allocated");
}

static void
fulltouch(char *s)
{
  int n = 8 * MB;
  char *p = sbrk(n);
  for(int i = 0; i < n; i += PGSIZE)
    p[i] = i / PGSIZE;
  for(int i = 0; i < n; i += PGSIZE)
    CHECK(p[i] == (char)(i / PGSIZE), "data");
}

static void
zeroed(char *s)
{
  char *p = sbrk(16 * PGSIZE);
  for(int i = 0; i < 16 * PGSIZE; i += 512)
    CHECK(p[i] == 0, "fresh heap reads as zero");
}

static void
shrinkfree(char *s)
{
  int before = freemem();
  int n = 256 * PGSIZE;
  char *p = sbrk(n);
  for(int i = 0; i < n; i += PGSIZE)
    p[i] = 1;
  CHECK(freemem() < before - 200, "pages allocated on touch");
  sbrk(-n);
  CHECK(freemem() >= before - 2, "negative sbrk frees touched pages");
}

// read() into an untouched page: the kernel faults it in.
static void
syscallwrite(char *s)
{
  int fds[2];
  char *p = sbrk(4 * PGSIZE);
  pipe(fds);
  write(fds[1], "lazy", 4);
  CHECK(read(fds[0], p + 2 * PGSIZE + 100, 4) == 4, "read into lazy page");
  CHECK(memcmp(p + 2 * PGSIZE + 100, "lazy", 4) == 0, "data");
}

// write() from an untouched page: copyin faults it in as zeros.
static void
syscallread(char *s)
{
  int fds[2];
  char buf[8];
  char *p = sbrk(4 * PGSIZE);
  pipe(fds);
  CHECK(write(fds[1], p + PGSIZE, 8) == 8, "write from lazy page");
  read(fds[0], buf, 8);
  for(int i = 0; i < 8; i++)
    CHECK(buf[i] == 0, "zeros");
}

// Touching memory above the break kills the process.
static void
abovebreak(char *s)
{
  int st;
  if(fork() == 0){
    char *top = sbrk(0);
    *(top + 10 * PGSIZE) = 1;
    exit(0);
  }
  wait(&st);
  CHECK(st == -1, "access above break killed");
}

// Touching the stack guard page kills the process.
static void
guardpage(char *s)
{
  int st;
  if(fork() == 0){
    char local;
    char *guard = (char*)(((uint64)&local & ~(PGSIZE - 1)) - PGSIZE);
    *guard = 1;
    exit(0);
  }
  wait(&st);
  CHECK(st == -1, "guard page access killed");
}

// Lazy pages that are never touched stay unmapped in a child.
static void
forklazy(char *s)
{
  int n = 32 * MB;
  char *p = sbrk(n);
  p[0] = 'p';
  if(fork() == 0){
    p[n - 1] = 'c';
    CHECK(p[0] == 'p', "child sees parent page");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(p[n - 1] == 0, "parent page untouched by child");
}

static void
toobig(char *s)
{
  // the address space is 256 GB; growing 1 GB at a time must stop
  // before the break reaches the trapframe.
  int i;
  for(i = 0; i < 300; i++){
    if(sbrk(1 << 30) == (char*)-1)
      break;
  }
  CHECK(i > 0 && i < 300, "growing into the trapframe fails");
}

struct test tests[] = {
  { sparse, "sparse" },
  { fulltouch, "fulltouch" },
  { zeroed, "zeroed" },
  { shrinkfree, "shrinkfree" },
  { syscallwrite, "syscallwrite" },
  { syscallread, "syscallread" },
  { abovebreak, "abovebreak" },
  { guardpage, "guardpage" },
  { forklazy, "forklazy" },
  { toobig, "toobig" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("lazytest", tests, argc, argv);
}
