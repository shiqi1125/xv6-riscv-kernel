#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return wait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int n;

  argint(0, &n);
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if(n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

// getprocinfo(pid, struct procinfo *info)
uint64
sys_getprocinfo(void)
{
  int pid;
  uint64 addr;

  argint(0, &pid);
  argaddr(1, &addr);
  if(pid == 0)
    pid = myproc()->pid;
  return procinfo(pid, addr);
}

// lockstat(prefix, reset): print contention counters of locks
// whose name starts with prefix; returns the total spin count.
uint64
sys_lockstat(void)
{
  char prefix[32];
  int reset;

  if(argstr(0, prefix, sizeof(prefix)) < 0)
    return -1;
  argint(1, &reset);
  return lockstat(prefix, reset);
}

// number of free physical pages.
uint64
sys_freemem(void)
{
  return kfreepages();
}
