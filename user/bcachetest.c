// Buffer cache tests: per-bucket locking and LRU eviction.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/fs.h"
#include "user/user.h"
#include "user/testlib.h"

#define NCHILD 4

static char buf[BSIZE];

static void
writefile(char *s, char *name, int nblocks, int seed)
{
  unlink(name);
  int fd = open(name, O_CREATE | O_WRONLY);
  CHECK(fd >= 0, "create");
  for(int b = 0; b < nblocks; b++){
    memset(buf, seed + b, BSIZE);
    CHECK(write(fd, buf, BSIZE) == BSIZE, "write");
  }
  close(fd);
}

static int
verifyfile(char *name, int nblocks, int seed)
{
  int fd = open(name, O_RDONLY);
  if(fd < 0)
    return 0;
  for(int b = 0; b < nblocks; b++){
    if(read(fd, buf, BSIZE) != BSIZE || buf[0] != (char)(seed + b) ||
       buf[BSIZE - 1] != (char)(seed + b)){
      close(fd);
      return 0;
    }
  }
  close(fd);
  return 1;
}

// Several processes each reading their own small file: different
// blocks hash to different buckets, so spins should stay low.
static void
parallelread(char *s)
{
  char name[] = "bc.p0";
  for(int i = 0; i < NCHILD; i++){
    name[4] = '0' + i;
    writefile(s, name, 2, i * 10);
  }
  lockstat("bcache", 1);
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      name[4] = '0' + i;
      for(int r = 0; r < 200; r++)
        if(!verifyfile(name, 2, i * 10))
          exit(1);
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "readers");
  // Contention is reported, not asserted: under QEMU a lock holder
  // can be descheduled by the host, which inflates spin counts.
  printf("[bcache spins: %d] ", lockstat("bcache", 0));
}

// A file larger than the cache forces eviction on every pass.
static void
bigfile(char *s)
{
  int n = 3 * 30 + 7;          // well over NBUF blocks
  writefile(s, "bc.big", n, 3);
  for(int r = 0; r < 3; r++)
    CHECK(verifyfile("bc.big", n, 3), "contents after eviction");
  unlink("bc.big");
}

static void
sharedread(char *s)
{
  writefile(s, "bc.sh", 8, 50);
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      for(int r = 0; r < 50; r++)
        if(!verifyfile("bc.sh", 8, 50))
          exit(1);
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "concurrent readers of one file");
}

static void
rewrite(char *s)
{
  writefile(s, "bc.rw", 40, 1);
  writefile(s, "bc.rw", 40, 2);
  CHECK(verifyfile("bc.rw", 40, 2), "latest contents");
  unlink("bc.rw");
}

// Many small files created in parallel from different CPUs.
static void
manyfiles(char *s)
{
  for(int i = 0; i < NCHILD; i++){
    if(fork() == 0){
      char name[] = "bc.m00";
      name[4] = 'a' + i;
      for(int j = 0; j < 10; j++){
        name[5] = '0' + j;
        writefile(s, name, 1, i + j);
        if(!verifyfile(name, 1, i + j))
          exit(1);
        unlink(name);
      }
      exit(0);
    }
  }
  CHECK(waitall(NCHILD) == NCHILD, "parallel create/unlink");
}

static void
recreate(char *s)
{
  for(int r = 0; r < 20; r++){
    writefile(s, "bc.re", 3, r);
    CHECK(verifyfile("bc.re", 3, r), "contents");
    CHECK(unlink("bc.re") == 0, "unlink");
  }
  CHECK(open("bc.re", O_RDONLY) < 0, "gone");
}

struct test tests[] = {
  { parallelread, "parallelread" },
  { bigfile, "bigfile" },
  { sharedread, "sharedread" },
  { rewrite, "rewrite" },
  { manyfiles, "manyfiles" },
  { recreate, "recreate" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("bcachetest", tests, argc, argv);
}
