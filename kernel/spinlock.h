// Mutual exclusion lock.
struct spinlock {
  uint locked;       // Is the lock held?

  // For debugging:
  char *name;        // Name of lock.
  struct cpu *cpu;   // The cpu holding the lock.

  // Contention statistics, reported by lockstat().
  uint64 nacquire;   // number of acquire() calls
  uint64 nspin;      // failed test-and-set attempts while spinning
};

