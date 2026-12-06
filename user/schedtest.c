// Multilevel feedback queue scheduler tests.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/procinfo.h"
#include "user/user.h"
#include "user/testlib.h"

#define NLEVEL 3        // NMLFQ in kernel/param.h
#define BOOST 50        // MLFQ_BOOST in kernel/param.h

static volatile uint64 sink;

static int
mylevel(void)
{
  struct procinfo pi;
  if(getprocinfo(0, &pi) < 0)
    return -1;
  return pi.level;
}

static void
spin(int n)
{
  for(int i = 0; i < n; i++)
    sink += i;
}

// Spin forever; used as background CPU load.
static int
hog(void)
{
  int pid = fork();
  if(pid == 0){
    for(;;)
      spin(1000);
  }
  return pid;
}

static void
stophogs(int *pids, int n)
{
  for(int i = 0; i < n; i++)
    kill(pids[i]);
  for(int i = 0; i < n; i++)
    wait(0);
}

static void
startlevel(char *s)
{
  CHECK(mylevel() == 0, "new process starts at the top level");
}

// A process that keeps the CPU sinks to the bottom level.
static void
demote(char *s)
{
  int seen = 0;
  int start = uptime();
  while(uptime() - start < 3 * BOOST / 2){
    spin(100000);
    if(mylevel() == NLEVEL - 1){
      seen = 1;
      break;
    }
  }
  CHECK(seen, "cpu-bound process reaches the bottom level");
}

// A process that mostly sleeps stays near the top.
static void
sleeper(char *s)
{
  for(int i = 0; i < 20; i++){
    sleep(1);
    spin(1000);
    CHECK(mylevel() < NLEVEL - 1, "interactive process not demoted");
  }
}

// The periodic boost brings a demoted process back to the top.
static void
boost(char *s)
{
  int start = uptime(), demoted = 0, boosted = 0;
  while(uptime() - start < 3 * BOOST){
    spin(20000);
    int l = mylevel();
    if(l == NLEVEL - 1)
      demoted = 1;
    else if(demoted && l == 0){
      boosted = 1;
      break;
    }
  }
  CHECK(demoted, "demoted first");
  CHECK(boosted, "boosted back to level 0");
}

// Every CPU-bound process gets CPU time.
static void
nostarve(char *s)
{
  int n = 6, pids[6];
  int fds[2];
  pipe(fds);
  for(int i = 0; i < n; i++){
    if((pids[i] = fork()) == 0){
      int start = uptime();
      uint64 iters = 0;
      while(uptime() - start < 30){
        spin(1000);
        iters++;
      }
      write(fds[1], &iters, sizeof(iters));
      exit(0);
    }
  }
  for(int i = 0; i < n; i++){
    uint64 iters;
    CHECK(read(fds[0], &iters, sizeof(iters)) == sizeof(iters), "report");
    CHECK(iters > 0, "every hog made progress");
  }
  CHECK(waitall(n) == n, "children");
}

// With every CPU busy, a process that only does short bursts still
// gets the CPU quickly. Measures pipe round trips under load.
static void
response(char *s)
{
  int nhog = 4, pids[4];
  int ping[2], pong[2];
  char c = 0;

  for(int i = 0; i < nhog; i++)
    pids[i] = hog();
  sleep(10);                    // let the hogs sink

  pipe(ping);
  pipe(pong);
  int pid = fork();
  if(pid == 0){
    for(int i = 0; i < 50; i++){
      read(ping[0], &c, 1);
      write(pong[1], &c, 1);
    }
    exit(0);
  }
  int start = uptime();
  for(int i = 0; i < 50; i++){
    write(ping[1], &c, 1);
    read(pong[0], &c, 1);
  }
  int elapsed = uptime() - start;
  wait(0);
  stophogs(pids, nhog);
  printf("[50 round trips with %d hogs: %d ticks] ", nhog, elapsed);
  CHECK(elapsed < 25, "interactive round trips are fast under load");
}

struct test tests[] = {
  { startlevel, "startlevel" },
  { demote, "demote" },
  { sleeper, "sleeper" },
  { boost, "boost" },
  { nostarve, "nostarve" },
  { response, "response" },
  { 0, 0 },
};

int
main(int argc, char *argv[])
{
  runall("schedtest", tests, argc, argv);
}
