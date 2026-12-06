// mmap / munmap tests.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "user/testlib.h"

#define PGSIZE 4096
#define FAILED ((char*)-1)
#define NVMAS 16                 // NVMA in kernel/param.h

// Create file f holding npages pages, page i filled with 'A'+i.
static void
mkfile(char *s, char *f, int npages)
{
  char buf[512];
  unlink(f);
  int fd = open(f, O_WRONLY | O_CREATE);
  CHECK(fd >= 0, "create");
  for(int i = 0; i < npages; i++){
    memset(buf, 'A' + i, sizeof(buf));
    for(int j = 0; j < PGSIZE / sizeof(buf); j++)
      CHECK(write(fd, buf, sizeof(buf)) == sizeof(buf), "write");
  }
  close(fd);
}

static int
pageis(char *p, char c)
{
  for(int i = 0; i < PGSIZE; i += 128)
    if(p[i] != c)
      return 0;
  return 1;
}

// Read page n of file f back with read().
static char
filebyte(char *f, int n)
{
  char c = 0;
  int fd = open(f, O_RDONLY);
  static char buf[PGSIZE];       // the user stack is only one page
  for(int i = 0; i <= n; i++){
    if(read(fd, buf, PGSIZE) != PGSIZE)
      break;
    c = buf[10];
  }
  close(fd);
  return c;
}

static void
readonly(char *s)
{
  mkfile(s, "mm.ro", 3);
  int fd = open("mm.ro", O_RDONLY);
  char *p = mmap(0, 3 * PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
  CHECK(p != FAILED, "mmap");
  close(fd);                     // the mapping keeps the file open
  for(int i = 0; i < 3; i++)
    CHECK(pageis(p + i * PGSIZE, 'A' + i), "contents");
  CHECK(munmap(p, 3 * PGSIZE) == 0, "munmap");
}

static void
privatewrite(char *s)
{
  mkfile(s, "mm.pw", 2);
  int fd = open("mm.pw", O_RDONLY);
  char *p = mmap(0, 2 * PGSIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  CHECK(p != FAILED, "mmap private writable on read-only fd");
  memset(p, 'z', 2 * PGSIZE);
  CHECK(pageis(p, 'z'), "private write visible");
  munmap(p, 2 * PGSIZE);
  close(fd);
  CHECK(filebyte("mm.pw", 0) == 'A', "file unchanged");
}

static void
sharedwrite(char *s)
{
  mkfile(s, "mm.sw", 2);
  int fd = open("mm.sw", O_RDWR);
  char *p = mmap(0, 2 * PGSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  CHECK(p != FAILED, "mmap");
  memset(p + PGSIZE, 'q', PGSIZE);
  CHECK(munmap(p, 2 * PGSIZE) == 0, "munmap");
  close(fd);
  CHECK(filebyte("mm.sw", 0) == 'A', "page 0 unchanged");
  CHECK(filebyte("mm.sw", 1) == 'q', "page 1 written back");
}

static void
unmapfront(char *s)
{
  mkfile(s, "mm.uf", 4);
  int fd = open("mm.uf", O_RDWR);
  char *p = mmap(0, 4 * PGSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  p[0] = 'x';
  p[3 * PGSIZE] = 'y';
  CHECK(munmap(p, 2 * PGSIZE) == 0, "munmap front");
  CHECK(pageis(p + 2 * PGSIZE, 'C'), "rest still mapped");
  CHECK(munmap(p + 2 * PGSIZE, 2 * PGSIZE) == 0, "munmap rest");
  close(fd);
}

static void
unmapback(char *s)
{
  mkfile(s, "mm.ub", 4);
  int fd = open("mm.ub", O_RDONLY);
  char *p = mmap(0, 4 * PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
  CHECK(munmap(p + 3 * PGSIZE, PGSIZE) == 0, "munmap back");
  CHECK(pageis(p, 'A') && pageis(p + 2 * PGSIZE, 'C'), "front still mapped");
  CHECK(munmap(p, 3 * PGSIZE) == 0, "munmap rest");
  close(fd);
}

static void
pasteof(char *s)
{
  mkfile(s, "mm.eof", 1);
  int fd = open("mm.eof", O_RDONLY);
  char *p = mmap(0, 3 * PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
  CHECK(pageis(p, 'A'), "first page");
  CHECK(pageis(p + PGSIZE, 0) && pageis(p + 2 * PGSIZE, 0), "past EOF reads zero");
  munmap(p, 3 * PGSIZE);
  close(fd);
}

static void
twomaps(char *s)
{
  mkfile(s, "mm.two", 2);
  int fd = open("mm.two", O_RDONLY);
  char *a = mmap(0, 2 * PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
  char *b = mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, fd, PGSIZE);
  CHECK(a != FAILED && b != FAILED && a != b, "two mappings");
  CHECK(pageis(a + PGSIZE, 'B') && pageis(b, 'B'), "offset mapping");
  munmap(a, 2 * PGSIZE);
  munmap(b, PGSIZE);
  close(fd);
}

static void
badprot(char *s)
{
  mkfile(s, "mm.bp", 1);
  int fd = open("mm.bp", O_RDONLY);
  CHECK(mmap(0, PGSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) == FAILED,
        "shared writable mapping of read-only fd rejected");
  close(fd);
  fd = open("mm.bp", O_WRONLY);
  CHECK(mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0) == FAILED,
        "readable mapping of write-only fd rejected");
  close(fd);
}

static void
badargs(char *s)
{
  CHECK(mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, 15, 0) == FAILED, "closed fd");
  CHECK(mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, -1, 0) == FAILED, "negative fd");
  CHECK(mmap(0, 0, PROT_READ, MAP_PRIVATE, 0, 0) == FAILED, "zero length");
  CHECK(munmap((void*)0x1001, PGSIZE) < 0, "unaligned munmap");
  CHECK(munmap(sbrk(0), PGSIZE) < 0, "munmap of unmapped range");
}

static void
forkshare(char *s)
{
  mkfile(s, "mm.fk", 2);
  int fd = open("mm.fk", O_RDWR);
  char *p = mmap(0, 2 * PGSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  p[0] = 'P';                    // fault in before fork
  if(fork() == 0){
    CHECK(p[0] == 'P', "child sees parent's page");
    CHECK(pageis(p + PGSIZE, 'B'), "child faults in from file");
    exit(0);
  }
  CHECK(waitall(1) == 1, "child");
  munmap(p, 2 * PGSIZE);
  close(fd);
}

static void
exitwriteback(char *s)
{
  mkfile(s, "mm.ex", 1);
  if(fork() == 0){
    int fd = open("mm.ex", O_RDWR);
    char *p = mmap(0, PGSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    memset(p, 'e', PGSIZE);
    exit(0);                     // no munmap: exit must write back
  }
  CHECK(waitall(1) == 1, "child");
  CHECK(filebyte("mm.ex", 0) == 'e', "written back at exit");
}

// The per-process region table has a fixed size.
static void
manymaps(char *s)
{
  char *maps[NVMAS + 1];
  int i;

  mkfile(s, "mm.many", 1);
  int fd = open("mm.many", O_RDONLY);
  for(i = 0; i < NVMAS + 1; i++){
    maps[i] = mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
    if(maps[i] == FAILED)
      break;
    CHECK(maps[i][0] == 'A', "contents");
  }
  CHECK(i == NVMAS, "table holds exactly NVMA regions");
  for(int j = 0; j < i; j++)
    CHECK(munmap(maps[j], PGSIZE) == 0, "munmap");
  CHECK(mmap(0, PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0) != FAILED, "slots reused");
  close(fd);
}

struct test tests[] = {
  { readonly, "readonly" },
  { privatewrite, "privatewrite" },
  { sharedwrite, "sharedwrite" },
  { unmapfront, "unmapfront" },
  { unmapback, "unmapback" },
  { pasteof, "pasteof" },
  { twomaps, "twomaps" },
  { badprot, "badprot" },
  { badargs, "badargs" },
  { forkshare, "forkshare" },
  { exitwriteback, "exitwriteback" },
  { manymaps, "manymaps" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("mmaptest", tests, argc, argv);
}
