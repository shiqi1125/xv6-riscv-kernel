// Copy-on-write fork tests.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "user/testlib.h"

#define PGSIZE 4096

// Fill [p, p+n) with a pattern derived from the address.
static void
fill(char *p, int n, int seed)
{
  for(int i = 0; i < n; i += PGSIZE)
    *(int*)(p + i) = seed ^ i;
}

static int
check(char *p, int n, int seed)
{
  for(int i = 0; i < n; i += PGSIZE)
    if(*(int*)(p + i) != (seed ^ i))
      return 0;
  return 1;
}

// More than half of free memory: only fits twice with COW.
static void
bigfork(char *s)
{
  int n = (freemem() * 2 / 3) * PGSIZE;
  char *p = sbrk(n);
  CHECK(p != (char*)-1, "sbrk");
  fill(p, n, 0x1234);

  int pid = fork();
  CHECK(pid >= 0, "fork with most of memory in use");
  if(pid == 0){
    CHECK(check(p, n, 0x1234), "child sees parent data");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(check(p, n, 0x1234), "parent data intact");
}

// Child writes must not leak into the parent.
static void
childwrite(char *s)
{
  int n = 64 * PGSIZE;
  char *p = sbrk(n);
  fill(p, n, 7);
  int pid = fork();
  if(pid == 0){
    fill(p, n, 8);
    CHECK(check(p, n, 8), "child sees its own writes");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(check(p, n, 7), "parent unaffected by child writes");
}

// Parent writes after fork must not leak into the child.
static void
parentwrite(char *s)
{
  int n = 32 * PGSIZE;
  int fds[2];
  char c;
  char *p = sbrk(n);
  fill(p, n, 11);
  pipe(fds);
  int pid = fork();
  if(pid == 0){
    read(fds[0], &c, 1);          // wait for the parent's writes
    CHECK(check(p, n, 11), "child keeps pre-fork data");
    exit(0);
  }
  fill(p, n, 12);
  write(fds[1], "x", 1);
  CHECK(waitall(1) == 1, "child");
  CHECK(check(p, n, 12), "parent sees its own writes");
}

// Three generations writing to shared pages.
static void
threegen(char *s)
{
  int n = 16 * PGSIZE;
  char *p = sbrk(n);
  fill(p, n, 1);
  if(fork() == 0){
    fill(p, n / 2, 2);
    if(fork() == 0){
      fill(p, n / 4, 3);
      CHECK(check(p, n / 4, 3), "grandchild");
      exit(0);
    }
    CHECK(waitall(1) == 1, "grandchild");
    CHECK(check(p, n / 2, 2), "child after grandchild");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(check(p, n, 1), "parent");
}

// The kernel writing into a COW page (read() into a buffer).
static void
kernelwrite(char *s)
{
  int fds[2];
  char *buf = sbrk(PGSIZE);
  memset(buf, 'a', PGSIZE);
  pipe(fds);
  int pid = fork();
  if(pid == 0){
    CHECK(read(fds[0], buf, 6) == 6, "read into cow page");
    CHECK(memcmp(buf, "hello!", 6) == 0, "data");
    exit(0);
  }
  write(fds[1], "hello!", 6);
  CHECK(waitall(1) == 1, "child");
  CHECK(buf[0] == 'a', "parent buffer untouched");
}

// wait() copies the exit status into a shared page.
static void
waitstatus(char *s)
{
  int *st = (int*)sbrk(PGSIZE);
  *st = -7;
  if(fork() == 0){
    if(fork() == 0)
      exit(42);
    CHECK(wait(st) > 0 && *st == 42, "status written through cow");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(*st == -7, "parent copy unchanged");
}

// Many children, each dirtying a different page.
static void
manychildren(char *s)
{
  int nchild = 20;
  int n = nchild * PGSIZE;
  char *p = sbrk(n);
  memset(p, 0, n);
  for(int i = 0; i < nchild; i++){
    if(fork() == 0){
      p[i * PGSIZE] = i + 1;
      for(int j = 0; j < nchild; j++)
        CHECK(p[j * PGSIZE] == (j == i ? i + 1 : 0), "only own page changed");
      exit(0);
    }
  }
  CHECK(waitall(nchild) == nchild, "children");
  for(int j = 0; j < nchild; j++)
    CHECK(p[j * PGSIZE] == 0, "parent pages unchanged");
}

// Shared pages are freed once every process is gone.
static void
noleak(char *s)
{
  sbrk(128 * PGSIZE);
  int before = freemem();
  for(int round = 0; round < 10; round++){
    if(fork() == 0){
      char *p = sbrk(0) - 128 * PGSIZE;
      for(int i = 0; i < 128; i++)
        p[i * PGSIZE] = i;
      exit(0);
    }
    CHECK(waitall(1) == 1, "child");
  }
  CHECK(freemem() == before, "free memory restored after children exit");
}

// fork then exec releases the shared image.
static void
forkexec(char *s)
{
  int before = freemem();
  for(int i = 0; i < 5; i++){
    if(fork() == 0){
      char *argv[] = { "echo", 0 };
      exec("echo", argv);
      exit(1);
    }
    CHECK(waitall(1) == 1, "exec child");
  }
  CHECK(freemem() == before, "no pages leaked across exec");
}

// A child shrinking its heap does not affect the parent.
static void
childshrink(char *s)
{
  int n = 16 * PGSIZE;
  char *p = sbrk(n);
  fill(p, n, 99);
  if(fork() == 0){
    sbrk(-n);
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(check(p, n, 99), "parent heap intact");
}

struct test tests[] = {
  { bigfork, "bigfork" },
  { childwrite, "childwrite" },
  { parentwrite, "parentwrite" },
  { threegen, "threegen" },
  { kernelwrite, "kernelwrite" },
  { waitstatus, "waitstatus" },
  { manychildren, "manychildren" },
  { noleak, "noleak" },
  { forkexec, "forkexec" },
  { childshrink, "childshrink" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("cowtest", tests, argc, argv);
}
