// Buffer cache.
//
// The buffer cache holds cached copies of disk block contents.
// Caching disk blocks in memory reduces the number of disk reads
// and also provides a synchronization point for disk blocks used
// by multiple processes.
//
// Buffers live in a hash table keyed by block number. Each bucket
// has its own spinlock, so lookups of different blocks on
// different CPUs do not contend. Recycling a buffer for a block
// that is not cached needs to search every bucket for the least
// recently used free buffer; that path is serialized by
// bcache.evict so only one CPU moves buffers between buckets at a
// time.
//
// Interface:
// * To get a buffer for a particular disk block, call bread.
// * After changing buffer data, call bwrite to write it to disk.
// * When done with the buffer, call brelse.
// * Do not use the buffer after calling brelse.
// * Only one process at a time can use a buffer,
//     so do not keep them longer than necessary.


#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

struct bucket {
  struct spinlock lock;
  struct buf head;      // dummy head of a singly linked chain
  char name[12];
};

struct {
  struct spinlock evict;
  struct buf buf[NBUF];
  struct bucket bucket[NBUCKET];
} bcache;

static inline int
hash(uint dev, uint blockno)
{
  return (dev * 31 + blockno) % NBUCKET;
}

void
binit(void)
{
  struct buf *b;

  initlock(&bcache.evict, "bcache.evict");
  lockstat_register(&bcache.evict);
  for(int i = 0; i < NBUCKET; i++){
    struct bucket *bk = &bcache.bucket[i];
    safestrcpy(bk->name, "bcache.b00", sizeof(bk->name));
    bk->name[8] = '0' + i / 10;
    bk->name[9] = '0' + i % 10;
    initlock(&bk->lock, bk->name);
    lockstat_register(&bk->lock);
    bk->head.next = 0;
  }

  // Spread the free buffers over the buckets.
  for(b = bcache.buf; b < bcache.buf+NBUF; b++){
    struct bucket *bk = &bcache.bucket[(b - bcache.buf) % NBUCKET];
    initsleeplock(&b->lock, "buffer");
    b->refcnt = 0;
    b->lastuse = 0;
    b->next = bk->head.next;
    bk->head.next = b;
  }
}

// Look for dev/blockno in bucket bk, whose lock must be held.
static struct buf*
lookup(struct bucket *bk, uint dev, uint blockno)
{
  for(struct buf *b = bk->head.next; b; b = b->next){
    if(b->dev == dev && b->blockno == blockno)
      return b;
  }
  return 0;
}

// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b, *prev, *best, *bestprev;
  int id = hash(dev, blockno);
  struct bucket *bk = &bcache.bucket[id];

  // Fast path: the block is cached.
  acquire(&bk->lock);
  if((b = lookup(bk, dev, blockno)) != 0){
    b->refcnt++;
    release(&bk->lock);
    acquiresleep(&b->lock);
    return b;
  }
  release(&bk->lock);

  // Slow path. Only one CPU evicts at a time.
  acquire(&bcache.evict);

  // Someone may have cached the block while we waited.
  acquire(&bk->lock);
  if((b = lookup(bk, dev, blockno)) != 0){
    b->refcnt++;
    release(&bk->lock);
    release(&bcache.evict);
    acquiresleep(&b->lock);
    return b;
  }
  release(&bk->lock);

  // Find the least recently used free buffer in any bucket. The
  // lock of the bucket holding the current best candidate stays
  // held so the candidate cannot be taken. Holding two bucket
  // locks is safe because every other path holds at most one and
  // evictors are serialized by bcache.evict.
  struct bucket *holding = 0;
  best = bestprev = 0;
  for(int i = 0; i < NBUCKET; i++){
    struct bucket *cur = &bcache.bucket[i];
    acquire(&cur->lock);
    int found = 0;
    prev = &cur->head;
    for(b = cur->head.next; b; prev = b, b = b->next){
      if(b->refcnt == 0 && (best == 0 || b->lastuse < best->lastuse)){
        best = b;
        bestprev = prev;
        found = 1;
      }
    }
    if(found){
      if(holding)
        release(&holding->lock);
      holding = cur;
    } else {
      release(&cur->lock);
    }
  }
  if(best == 0)
    panic("bget: no buffers");

  // Unlink from its bucket and move it to ours.
  bestprev->next = best->next;
  if(holding != bk){
    release(&holding->lock);
    acquire(&bk->lock);
  }
  best->next = bk->head.next;
  bk->head.next = best;
  best->dev = dev;
  best->blockno = blockno;
  best->valid = 0;
  best->refcnt = 1;
  release(&bk->lock);
  release(&bcache.evict);

  acquiresleep(&best->lock);
  return best;
}

// Return a locked buf with the contents of the indicated block.
struct buf*
bread(uint dev, uint blockno)
{
  struct buf *b;

  b = bget(dev, blockno);
  if(!b->valid) {
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

// Write b's contents to disk.  Must be locked.
void
bwrite(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("bwrite");
  virtio_disk_rw(b, 1);
}

// Release a locked buffer.
// Record when it became free for LRU eviction.
void
brelse(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  struct bucket *bk = &bcache.bucket[hash(b->dev, b->blockno)];
  acquire(&bk->lock);
  b->refcnt--;
  if(b->refcnt == 0)
    b->lastuse = ticks;
  release(&bk->lock);
}

void
bpin(struct buf *b) {
  struct bucket *bk = &bcache.bucket[hash(b->dev, b->blockno)];
  acquire(&bk->lock);
  b->refcnt++;
  release(&bk->lock);
}

void
bunpin(struct buf *b) {
  struct bucket *bk = &bcache.bucket[hash(b->dev, b->blockno)];
  acquire(&bk->lock);
  b->refcnt--;
  release(&bk->lock);
}
