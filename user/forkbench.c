// Measures fork()+exit()+wait() latency for a process with a
// large, fully touched address space.
//
//   forkbench [megabytes] [iterations]

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096

int
main(int argc, char *argv[])
{
  int mb = argc > 1 ? atoi(argv[1]) : 64;
  int iters = argc > 2 ? atoi(argv[2]) : 200;
  int n = mb * 1024 * 1024;

  char *p = sbrk(n);
  if(p == (char*)-1){
    printf("forkbench: sbrk %d MB failed\n", mb);
    exit(1);
  }
  for(int i = 0; i < n; i += PGSIZE)
    p[i] = i;

  int start = uptime();
  for(int i = 0; i < iters; i++){
    int pid = fork();
    if(pid < 0){
      printf("forkbench: fork failed\n");
      exit(1);
    }
    if(pid == 0)
      exit(0);
    wait(0);
  }
  int ticks = uptime() - start;
  printf("forkbench: %d MB, %d forks in %d ticks (%d.%d ms per fork)\n",
         mb, iters, ticks, ticks * 100 / iters, (ticks * 1000 / iters) % 10);
  exit(0);
}
