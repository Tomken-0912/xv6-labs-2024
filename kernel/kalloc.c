// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end); //function protype let c know the funciton type ,because c will guess the type if the func its create after call
void super_freerange(void *pa_start, void *pa_end);   
void super_kfree(void *pa);                            
extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
}kmem,spkmem;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&spkmem.lock,"spkmem");
  freerange((void*)end, (void*)SUPERPAGEBASE);
  super_freerange((void*)SUPERPAGEBASE,(void*)PHYSTOP); //why i cant define macro 

}
// let the physcial memory be in the system 
void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}
void super_freerange(void*pa_start,void *pa_end)
{
char *r;
r=(char*)SUPERPGROUNDUP((uint64)pa_start);
for(;r+SUPERPGSIZE <= (char*)pa_end;r+=SUPERPGSIZE) //evrey loop should check if i plus this area i will touch end ? if i touch the end dont free this space
 {super_kfree(r);}
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}
void super_kfree(void*pa)
{
struct run *r;
if(((uint64)pa % SUPERPGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");
memset(pa,1,SUPERPGSIZE); //we fill junk before  the memory  back to system
r=(struct run*)pa;
acquire(&spkmem.lock);
r->next=spkmem.freelist;
spkmem.freelist=r;
release(&spkmem.lock); //know that spkmem is intialized and its not the same object with the kmem
}


// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void*kalloc(void)
{
  struct run *r; // we need run object in linux we use container_of to get the run object from the pointer returned by kalloc

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}
void *super_kalloc(void)
{
 struct run*r;
  acquire(&spkmem.lock);
  r=spkmem.freelist;
  if(r)
    spkmem.freelist=r->next;
  release(&spkmem.lock);
  if(r)
    {memset((char*)r,5,SUPERPGSIZE);}
 return (void*)r;
}












