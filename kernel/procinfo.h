// Scheduling statistics returned by getprocinfo().
// Shared between the kernel and user programs.
struct procinfo {
  int pid;
  int level;          // current MLFQ level, 0 is highest
  uint64 runticks;    // timer ticks spent running
  uint64 nsched;      // times picked by the scheduler
  uint64 created;     // tick at creation
  uint64 firstrun;    // tick of first dispatch, or -1
};
