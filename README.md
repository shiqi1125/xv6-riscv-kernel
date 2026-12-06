# xv6-riscv-kernel

An extended version of MIT's [xv6](https://github.com/mit-pdos/xv6-riscv), a
small Unix-like teaching kernel for 64-bit RISC-V. On top of the base kernel
this tree adds demand paging, copy-on-write fork, file-backed `mmap`, a
multilevel feedback queue scheduler, and a more scalable page allocator and
buffer cache. It also includes user-space stress tests that boot the kernel
under QEMU and run in CI.

## Features

### Virtual memory
- **Lazy heap allocation.** `sbrk()` only moves the program break. Pages are
  allocated and zeroed on first touch, so reserving a large heap costs nothing
  until it is used. `copyin`/`copyout` fault pages in when a system call
  touches them first.
- **Copy-on-write fork.** `fork()` shares the parent's pages instead of copying
  them. Writable pages become read-only in both page tables and carry a COW bit
  in a reserved PTE bit (`PTE_COW`). The first write takes a private copy. If
  only one reference remains, the page is simply made writable again.
- **Per-page reference counts.** Every physical page has a reference count, so
  pages shared by COW and by `mmap` are freed only when the last mapping goes
  away.
- **`mmap` / `munmap`.** File-backed mappings with `PROT_READ`/`PROT_WRITE`/`PROT_EXEC`
  and `MAP_SHARED`/`MAP_PRIVATE`. Pages are read from the file on first access.
  Shared writable mappings are written back on `munmap`, `exit` and `exec`.
  A region can be unmapped from either end. Mappings are inherited across
  `fork`.
- **Fault handling in one place.** `vmfault()` handles COW writes, lazy heap
  pages and mmap pages for user traps and for kernel copies alike. Accesses
  above the break or to the stack guard page still kill the process.

### Scheduling
- **Multilevel feedback queue** with three levels and time slices of 1, 2 and 4
  ticks:
  - runnable processes at a higher level always run first, round robin within
    a level;
  - a process that uses up its slice moves down a level;
  - time is charged across sleeps, so sleeping just before the slice expires
    does not keep a process on top;
  - every 50 ticks all processes are boosted back to the top level.
- Boosts are lock-free. The timer bumps an epoch counter, and each process
  catches up the next time the scheduler or the timer looks at it, so the
  interrupt handler never takes every process lock.
- `getprocinfo(pid, &info)` reports a process's level, run ticks, dispatch
  count and first-dispatch time.

### Concurrency
- **Per-CPU free lists.** Each CPU allocates from and frees to its own list
  under its own lock. A CPU that runs dry steals a batch from another CPU,
  never holding two allocator locks at once.
- **Hashed buffer cache.** The single global buffer-cache lock and LRU list are
  replaced by 13 hash buckets with their own locks. Cache hits touch one bucket
  only. Misses are serialized by an eviction lock and recycle the least
  recently used free buffer, by timestamp, from any bucket.
- **Lock statistics.** Spinlocks count acquisitions and failed test-and-set
  attempts. `lockstat(prefix, reset)` prints the counters for the allocator
  and buffer-cache locks.

### New system calls

| call | description |
|---|---|
| `mmap(addr, len, prot, flags, fd, off)` | map a file; `addr` is a hint and is ignored |
| `munmap(addr, len)` | unmap from the start or end of a region |
| `getprocinfo(pid, info)` | scheduling statistics, `pid` 0 means self |
| `lockstat(prefix, reset)` | print or clear lock contention counters |
| `freemem()` | number of free physical pages |

## Layout

```
kernel/
  kalloc.c      per-CPU free lists, page stealing, page reference counts
  vm.c          lazy allocation, copy-on-write, vmfault(), copyin/copyout
  mmap.c        VMAs, mmap/munmap, fault-in and write-back
  proc.c        MLFQ scheduler, fork/exit/exec integration
  bio.c         hash-bucketed buffer cache
  spinlock.c    lock statistics
  trap.c        page-fault dispatch, timer-driven slice accounting
user/
  testlib.h     test harness: each test runs in its own child process
  cowtest.c     copy-on-write fork
  lazytest.c    lazy heap allocation
  mmaptest.c    mmap / munmap
  schedtest.c   MLFQ scheduling behaviour
  kalloctest.c  allocator stealing, reference counts, leaks
  bcachetest.c  buffer cache eviction and parallel access
  racetest.c    concurrent fork/exit, pipes, files, mmap, kill
  forkbench.c   fork latency with a large touched address space
scripts/
  run_tests.py  boots QEMU, runs the suites from the shell, checks results
```

## Building and running

You need a RISC-V GNU toolchain and QEMU. On Ubuntu:

```sh
sudo apt-get install gcc-riscv64-linux-gnu binutils-riscv64-linux-gnu qemu-system-misc
```

Boot to a shell (exit QEMU with `Ctrl-a x`):

```sh
make qemu            # 3 harts by default
make qemu CPUS=8
```

From the xv6 shell:

```
$ cowtest              # run one suite
$ mmaptest sharedwrite # run a single test
$ forkbench 64 200     # 200 forks of a process with 64 MB touched
```

Run every suite automatically, the same way CI does:

```sh
make test CPUS=3
python3 scripts/run_tests.py --cpus 8 schedtest racetest
```

## Tests and CI

The seven suites hold 60 tests. Each test runs in a forked child, so a crash
or a deliberate kill fails only that test. Many tests also check that
`freemem()` returns to its starting value, which catches page leaks in the
COW, mmap and exit paths.

GitHub Actions builds the kernel and runs all suites under QEMU with 1, 3 and
8 harts on every push.

## Debugging

`make qemu-gdb` starts QEMU with a GDB stub. Then attach with
`gdb-multiarch kernel/kernel` from another terminal (`.gdbinit` is generated).
Press `Ctrl-p` in the console for a process listing, which now also shows each
process's MLFQ level and run ticks.

## License

xv6 is copyright Frans Kaashoek, Robert Morris and Russ Cox, MIT license (see
`LICENSE`). The upstream xv6 README is kept as `README`.
