// Buffer cache.
//
// The buffer cache is a linked list of buf structures holding
// cached copies of disk block contents.  Caching disk blocks
// in memory reduces the number of disk reads and also provides
// a synchronization point for disk blocks used by multiple processes.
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

struct hashbucket
{
struct spinlock lock; //every bucket should have a lock 
struct buf head;
};
static struct hashbucket bio[bucketbuffer] ;
struct spinlock evictlock;
struct {
  struct spinlock lock;
  struct buf buf[NBUF];

  // Linked list of all buffers, through prev/next.
  // Sorted by how recently the buffer was used.
  // head.next is most recent, head.prev is least.
  struct buf head;
} bcache;
void
binit(void)
{
  struct buf *b;
  
  initlock(&bcache.lock, "bcache");
  for(uint a=0;a<bucketbuffer;a++)
  {
   initlock(&bio[a].lock,"biolock");
   bio[a].head.next=&bio[a].head;
   bio[a].head.prev=&bio[a].head;
  }
  initlock(&evictlock,"evictlock");
  for(b=bcache.buf;b<bcache.buf+NBUF;b++)
  { b->refcnt = 0;
    b->valid=0;                     
    initsleeplock(&b->lock, "buffer"); 
    b->prev=&bio[0].head;
    b->next=bio[0].head.next;
    bio[0].head.next->prev=b;
    bio[0].head.next=b;
  }}



//intilize per bio hash 


// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b;
  uint idx = blockno%bucketbuffer;
  // Is the block already cached?
   acquire(&bio[idx].lock);
  for(b=bio[idx].head.next;b!=&bio[idx].head;b=b->next)
  {
    if(b->dev==dev && b->blockno==blockno)   
       {
        b->refcnt++;
        release(&bio[idx].lock);
        acquiresleep(&b->lock);
        return b ;
       }
  } 
  release(&bio[idx].lock);
  for(uint a =0 ;a<bucketbuffer;a++)
  { if(a==idx)
     {continue;}
     acquire(&bio[a].lock);
      for(b=bio[a].head.next;b!=&bio[a].head;b=b->next)
      {
      if(b->dev==dev && b->blockno==blockno)   
       {
        b->refcnt++;
        release(&bio[a].lock);
        acquiresleep(&b->lock);
        return b ;
       }
    } release(&bio[a].lock);
  }
  // Not cached.
  // Recycle the least recently used (LRU) unused buffer.
    acquire(&evictlock);
    acquire(&bio[idx].lock);
    for(b = bio[idx].head.next; b != &bio[idx].head; b = b->next){
      if(b->dev == dev && b->blockno == blockno){
        b->refcnt++;
        release(&bio[idx].lock);
        release(&evictlock);
        acquiresleep(&b->lock);
        return b;
      }
    }
    release(&bio[idx].lock);
  
     for(uint a = 0; a < bucketbuffer; a++){
    acquire(&bio[a].lock);
    for(b = bio[a].head.next; b != &bio[a].head; b = b->next){
      if(b->refcnt == 0){
        b->dev = dev;
        b->blockno = blockno;
        b->valid = 0;
        b->refcnt = 1;

        if(a == idx){
          release(&bio[a].lock);
          release(&evictlock);
          acquiresleep(&b->lock);
          return b;
        }

        b->next->prev = b->prev;
        b->prev->next = b->next;
        release(&bio[a].lock);

        acquire(&bio[idx].lock);
        b->prev = &bio[idx].head;
        b->next = bio[idx].head.next;
        bio[idx].head.next->prev = b;
        bio[idx].head.next = b;
        release(&bio[idx].lock);

        release(&evictlock);
        acquiresleep(&b->lock);
        return b;
      }
    }
    release(&bio[a].lock);
  }

  release(&evictlock);
  panic("bget: no buffers");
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
// Move to the head of the most-recently-used list.
void
brelse(struct buf *b)
{
    if(!holdingsleep(&b->lock))
        panic("brelse");

    releasesleep(&b->lock);
    uint idx = (b->blockno) % bucketbuffer;

    acquire(&bio[idx].lock);
    b->refcnt--;
    release(&bio[idx].lock);
}

void
bpin(struct buf *b) {
  uint idx = (b->blockno) % bucketbuffer;

    acquire(&bio[idx].lock);
    b->refcnt++;
    release(&bio[idx].lock);
}

void
bunpin(struct buf *b) {
  uint idx = (b->blockno) % bucketbuffer;

    acquire(&bio[idx].lock);
    b->refcnt--;
    release(&bio[idx].lock);
}


