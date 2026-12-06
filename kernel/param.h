#define NPROC        64  // maximum number of processes
#define NCPU          8  // maximum number of CPUs
#define NOFILE       16  // open files per process
#define NFILE       100  // open files per system
#define NINODE       50  // maximum number of active i-nodes
#define NDEV         10  // maximum major device number
#define ROOTDEV       1  // device number of file system root disk
#define MAXARG       32  // max exec arguments
#define MAXOPBLOCKS  10  // max # of blocks any FS op writes
#define LOGSIZE      (MAXOPBLOCKS*3)  // max data blocks in on-disk log
#define NBUF         (MAXOPBLOCKS*3)  // size of disk block cache
#define NBUCKET      13    // buffer cache hash buckets (prime)
#define FSSIZE       2000  // size of file system in blocks
#define MAXPATH      128   // maximum file path name
#define USERSTACK    1     // user stack pages

#define NVMA         16    // mmap regions per process
#define NLOCKSTAT    64    // locks tracked by lockstat()

// multilevel feedback queue scheduler
#define NMLFQ        3     // number of priority levels (0 = highest)
#define MLFQ_SLICE0  1     // time slice at level 0, in timer ticks
#define MLFQ_SLICE1  2
#define MLFQ_SLICE2  4
#define MLFQ_BOOST   50    // ticks between priority boosts
