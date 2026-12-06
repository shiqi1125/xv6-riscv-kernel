// Concurrency stress tests across fork, exit, pipes, files and
// memory. These run several processes on different CPUs at once to
// shake out races in locking.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "user/testlib.h"

#define PGSIZE 4096

static void
forkexit(char *s)
{
  for(int r = 0; r < 100; r++){
    int n = 0;
    for(int i = 0; i < 8; i++){
      int pid = fork();
      if(pid == 0)
        exit(0);
      if(pid > 0)
        n++;
    }
    CHECK(waitall(n) == n, "reap");
  }
}

static void
pipestorm(char *s)
{
  for(int i = 0; i < 4; i++){
    if(fork() == 0){
      for(int r = 0; r < 100; r++){
        int fds[2];
        char c = 'x';
        if(pipe(fds) < 0)
          exit(1);
        if(fork() == 0){
          write(fds[1], &c, 1);
          exit(0);
        }
        c = 0;
        read(fds[0], &c, 1);
        wait(0);
        close(fds[0]);
        close(fds[1]);
        if(c != 'x')
          exit(1);
      }
      exit(0);
    }
  }
  CHECK(waitall(4) == 4, "pipe workers");
}

// Several processes creating and unlinking the same names.
static void
createunlink(char *s)
{
  for(int i = 0; i < 4; i++){
    if(fork() == 0){
      char name[] = "rc.0";
      for(int r = 0; r < 100; r++){
        name[3] = '0' + r % 5;
        int fd = open(name, O_CREATE | O_RDWR);
        if(fd >= 0){
          write(fd, "abc", 3);
          close(fd);
        }
        unlink(name);
      }
      exit(0);
    }
  }
  CHECK(waitall(4) == 4, "workers");
}

static void
sbrkfork(char *s)
{
  for(int i = 0; i < 4; i++){
    if(fork() == 0){
      for(int r = 0; r < 50; r++){
        char *p = sbrk(16 * PGSIZE);
        p[0] = p[15 * PGSIZE] = r;
        if(fork() == 0){
          if(p[15 * PGSIZE] != (char)r)
            exit(1);
          p[0] = 0;
          exit(0);
        }
        wait(0);
        sbrk(-16 * PGSIZE);
      }
      exit(0);
    }
  }
  CHECK(waitall(4) == 4, "workers");
}

static void
killsleeper(char *s)
{
  for(int r = 0; r < 20; r++){
    int pid = fork();
    if(pid == 0){
      sleep(1000);
      exit(0);
    }
    sleep(1);
    kill(pid);
    int st;
    CHECK(wait(&st) == pid && st == -1, "killed child reaped");
  }
}

static void
mmapstorm(char *s)
{
  int fd = open("rc.map", O_CREATE | O_RDWR);
  char page[512];
  memset(page, 'm', sizeof(page));
  for(int i = 0; i < 16; i++)
    write(fd, page, sizeof(page));
  close(fd);
  for(int i = 0; i < 4; i++){
    if(fork() == 0){
      int fd = open("rc.map", O_RDONLY);
      for(int r = 0; r < 50; r++){
        char *p = mmap(0, 2 * PGSIZE, PROT_READ, MAP_PRIVATE, fd, 0);
        if(p == (char*)-1 || p[100] != 'm' || p[PGSIZE + 100] != 'm')
          exit(1);
        munmap(p, 2 * PGSIZE);
      }
      exit(0);
    }
  }
  CHECK(waitall(4) == 4, "workers");
  unlink("rc.map");
}

static void
execstorm(char *s)
{
  for(int r = 0; r < 10; r++){
    for(int i = 0; i < 4; i++){
      if(fork() == 0){
        char *argv[] = { "echo", 0 };
        exec("echo", argv);
        exit(1);
      }
    }
    CHECK(waitall(4) == 4, "exec children");
  }
}

// Children exit while the parent is already blocked in wait().
static void
waitmany(char *s)
{
  int n = 30;
  for(int i = 0; i < n; i++){
    if(fork() == 0){
      sleep(i % 3);
      exit(0);
    }
  }
  CHECK(waitall(n) == n, "all children reaped");
  CHECK(wait(0) < 0, "no children left");
}

static void
dirops(char *s)
{
  mkdir("rcd");
  for(int i = 0; i < 4; i++){
    if(fork() == 0){
      char name[] = "rcd/x0";
      name[4] = 'a' + i;
      for(int r = 0; r < 40; r++){
        name[5] = '0' + r % 10;
        mkdir(name);
        unlink(name);
      }
      exit(0);
    }
  }
  CHECK(waitall(4) == 4, "workers");
  CHECK(unlink("rcd") == 0, "directory empty afterwards");
}

// Killing a child that shares copy-on-write pages with its parent.
static void
killcow(char *s)
{
  int n = 64 * PGSIZE;
  char *p = sbrk(n);
  memset(p, 'k', n);
  int before = freemem();
  for(int r = 0; r < 10; r++){
    int pid = fork();
    if(pid == 0){
      for(;;)
        for(int i = 0; i < n; i += PGSIZE)
          p[i]++;
    }
    sleep(1);
    kill(pid);
    wait(0);
  }
  for(int i = 0; i < n; i += PGSIZE)
    CHECK(p[i] == 'k', "parent pages intact");
  CHECK(freemem() == before, "child copies freed");
}

struct test tests[] = {
  { forkexit, "forkexit" },
  { pipestorm, "pipestorm" },
  { createunlink, "createunlink" },
  { sbrkfork, "sbrkfork" },
  { killsleeper, "killsleeper" },
  { mmapstorm, "mmapstorm" },
  { execstorm, "execstorm" },
  { waitmany, "waitmany" },
  { dirops, "dirops" },
  { killcow, "killcow" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("racetest", tests, argc, argv);
}
