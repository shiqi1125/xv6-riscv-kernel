// mmap and munmap for file-backed memory.
//
// A process has a small fixed table of VMAs. mmap() only records
// the region; pages are read from the file by mmapfault() on first
// access. MAP_SHARED writable regions are written back to the file
// on munmap() and exit(). MAP_PRIVATE pages are private copies and
// are simply dropped. Regions are carved out downwards from just
// below the trapframe, well above the heap.

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"

// Find the region containing va, or 0.
struct vma*
vma_lookup(struct proc *p, uint64 va)
{
  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vma[i];
    if(v->used && va >= v->start && va < v->end)
      return v;
  }
  return 0;
}

// Read one page of the backing file into a fresh page and map it.
int
mmapfault(struct proc *p, struct vma *v, uint64 va, int write)
{
  int perm = PTE_U;

  if(write && (v->prot & PROT_WRITE) == 0)
    return -1;
  if(!write && (v->prot & (PROT_READ | PROT_EXEC)) == 0)
    return -1;

  if(v->prot & PROT_READ)
    perm |= PTE_R;
  if(v->prot & PROT_WRITE)
    perm |= PTE_W;
  if(v->prot & PROT_EXEC)
    perm |= PTE_X;

  char *mem = kalloc();
  if(mem == 0)
    return -1;
  memset(mem, 0, PGSIZE);

  // bytes past end of file read as zero.
  ilock(v->f->ip);
  readi(v->f->ip, 0, (uint64)mem, v->off + (va - v->start), PGSIZE);
  iunlock(v->f->ip);

  if(mappages(p->pagetable, va, PGSIZE, (uint64)mem, perm) != 0){
    kfree(mem);
    return -1;
  }
  return 0;
}

// Write a mapped page back to the file, in chunks small enough
// for one log transaction. Never extends the file.
static void
writeback(struct vma *v, uint64 va, uint64 pa)
{
  struct inode *ip = v->f->ip;
  uint64 off = v->off + (va - v->start);
  int max = ((MAXOPBLOCKS-1-1-2) / 2) * BSIZE;
  uint64 done = 0;

  while(done < PGSIZE){
    int n = PGSIZE - done;
    if(n > max)
      n = max;

    begin_op();
    ilock(ip);
    if(off + done >= ip->size){
      iunlock(ip);
      end_op();
      break;
    }
    if(off + done + n > ip->size)
      n = ip->size - (off + done);
    writei(ip, 0, pa + done, off + done, n);
    iunlock(ip);
    end_op();
    done += n;
  }
}

// Unmap [start, start+len) from v, writing shared dirty data back.
static void
vma_unmap(struct proc *p, struct vma *v, uint64 start, uint64 len)
{
  int shared = (v->flags & MAP_SHARED) && (v->prot & PROT_WRITE);

  for(uint64 va = start; va < start + len; va += PGSIZE){
    pte_t *pte = walk(p->pagetable, va, 0);
    if(pte == 0 || (*pte & PTE_V) == 0)
      continue;
    if(shared)
      writeback(v, va, PTE2PA(*pte));
    uvmunmap(p->pagetable, va, 1, 1);
  }

  if(start == v->start && start + len == v->end){
    fileclose(v->f);
    memset(v, 0, sizeof(*v));
  } else if(start == v->start){
    v->start += len;
    v->off += len;
  } else {
    v->end = start;
  }
}

uint64
sys_mmap(void)
{
  uint64 addr, len;
  int prot, flags, fd, off;
  struct file *f;
  struct proc *p = myproc();

  argaddr(0, &addr);   // placement hint, ignored
  argaddr(1, &len);
  argint(2, &prot);
  argint(3, &flags);
  argint(4, &fd);
  argint(5, &off);

  if(len == 0 || off < 0 || (off % PGSIZE) != 0)
    return -1;
  if(fd < 0 || fd >= NOFILE || (f = p->ofile[fd]) == 0 || f->type != FD_INODE)
    return -1;
  if(flags != MAP_SHARED && flags != MAP_PRIVATE)
    return -1;
  if((prot & PROT_READ) && !f->readable)
    return -1;
  // a private copy may be written even if the file is read-only.
  if((prot & PROT_WRITE) && flags == MAP_SHARED && !f->writable)
    return -1;

  len = PGROUNDUP(len);
  if(p->mmaptop < len || p->mmaptop - len < PGROUNDUP(p->sz))
    return -1;

  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vma[i];
    if(v->used)
      continue;
    v->used = 1;
    v->end = p->mmaptop;
    v->start = p->mmaptop - len;
    v->prot = prot;
    v->flags = flags;
    v->off = off;
    v->f = filedup(f);
    p->mmaptop = v->start;
    return v->start;
  }
  return -1;
}

uint64
sys_munmap(void)
{
  uint64 addr, len;
  struct proc *p = myproc();

  argaddr(0, &addr);
  argaddr(1, &len);

  if((addr % PGSIZE) != 0 || len == 0)
    return -1;
  len = PGROUNDUP(len);

  struct vma *v = vma_lookup(p, addr);
  if(v == 0 || addr + len > v->end)
    return -1;
  // punching a hole in the middle is not supported.
  if(addr != v->start && addr + len != v->end)
    return -1;

  vma_unmap(p, v, addr, len);
  return 0;
}

// Release every region; called from exit() and exec().
void
vma_release_all(struct proc *p)
{
  for(int i = 0; i < NVMA; i++){
    struct vma *v = &p->vma[i];
    if(v->used)
      vma_unmap(p, v, v->start, v->end - v->start);
  }
  p->mmaptop = TRAPFRAME;
}

// Give child np the parent's regions. Pages that are already
// present are shared: copy-on-write for private regions, directly
// for shared ones. Returns -1 if out of memory, with nothing
// left mapped in the child.
int
vma_fork(struct proc *p, struct proc *np)
{
  int i;

  for(i = 0; i < NVMA; i++){
    struct vma *v = &p->vma[i];
    if(!v->used)
      continue;
    if(uvmcopy(p->pagetable, np->pagetable, v->start, v->end,
               (v->flags & MAP_PRIVATE) != 0) < 0)
      goto err;
  }
  for(i = 0; i < NVMA; i++){
    np->vma[i] = p->vma[i];
    if(np->vma[i].used)
      filedup(np->vma[i].f);
  }
  np->mmaptop = p->mmaptop;
  return 0;

 err:
  // undo the page sharing for regions copied so far.
  for(int j = 0; j < i; j++){
    struct vma *v = &p->vma[j];
    if(v->used)
      uvmunmap(np->pagetable, v->start, (v->end - v->start) / PGSIZE, 1);
  }
  return -1;
}
