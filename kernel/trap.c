#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"
struct spinlock tickslock;
uint ticks;

extern char trampoline[], uservec[], userret[];

// in kernelvec.S, calls kerneltrap().
void kernelvec();
int mmaphandler(pagetable_t pagetable, uint64 fault_addr, uint64 vma_start,
                 uint64 file_off, struct file *file, uint prot);
extern int devintr();

void
trapinit(void)
{
  initlock(&tickslock, "time");
}

// set up to take exceptions and traps while in the kernel.
void
trapinithart(void)
{
  w_stvec((uint64)kernelvec);
}

//
// handle an interrupt, exception, or system call from user space.
// called from trampoline.S
//
void
usertrap(void)
{
  int which_dev = 0;

  if((r_sstatus() & SSTATUS_SPP) != 0)
    panic("usertrap: not from user mode");

  // send interrupts and exceptions to kerneltrap(),
  // since we're now in the kernel.
  w_stvec((uint64)kernelvec);

  struct proc *p = myproc();
  
  // save user program counter.
  p->trapframe->epc = r_sepc();
  
  if(r_scause() == 8){
    // system call

    if(killed(p))
      exit(-1);

    // sepc points to the ecall instruction,
    // but we want to return to the next instruction.
    p->trapframe->epc += 4;

    // an interrupt will change sepc, scause, and sstatus,
    // so enable only now that we're done with those registers.
    intr_on();

    syscall();
  
  }
  else if(r_scause() == 13 || r_scause() == 15){
    uint64 fault_addr = PGROUNDDOWN(r_stval());
    struct mmap_info *vma = 0;

    for(int i = 0; i < MAXMMAP; i++){
      if(p->mmap[i].valid &&
         fault_addr >= p->mmap[i].startaddrs &&
         fault_addr < p->mmap[i].startaddrs + p->mmap[i].size){
        vma = &p->mmap[i];
        break;
      }
    }

    if(vma == 0){
      printf("usertrap(): unmapped fault addr=0x%lx pid=%d\n", fault_addr, p->pid);
      setkilled(p);
    } else {
      uint64 file_off = vma->fileoff + (fault_addr - vma->startaddrs);
      if(mmaphandler(p->pagetable, fault_addr, vma->startaddrs, file_off, vma->f, vma->prot) == -1){
        setkilled(p);
      }
    }}
   else if((which_dev = devintr()) != 0){
    // ok
  }
 
  else {
    printf("usertrap(): unexpected scause 0x%lx pid=%d\n", r_scause(), p->pid);
    printf("            sepc=0x%lx stval=0x%lx\n", r_sepc(), r_stval());
    setkilled(p);
  }

  if(killed(p))
    exit(-1);

  // give up the CPU if this is a timer interrupt.
  if(which_dev == 2)
    yield();

  usertrapret();
}

//
// return to user space
//
void
usertrapret(void)
{
  struct proc *p = myproc();

  // we're about to switch the destination of traps from
  // kerneltrap() to usertrap(), so turn off interrupts until
  // we're back in user space, where usertrap() is correct.
  intr_off();

  // send syscalls, interrupts, and exceptions to uservec in trampoline.S
  uint64 trampoline_uservec = TRAMPOLINE + (uservec - trampoline);
  w_stvec(trampoline_uservec);

  // set up trapframe values that uservec will need when
  // the process next traps into the kernel.
  p->trapframe->kernel_satp = r_satp();         // kernel page table
  p->trapframe->kernel_sp = p->kstack + PGSIZE; // process's kernel stack
  p->trapframe->kernel_trap = (uint64)usertrap;
  p->trapframe->kernel_hartid = r_tp();         // hartid for cpuid()

  // set up the registers that trampoline.S's sret will use
  // to get to user space.
  
  // set S Previous Privilege mode to User.
  unsigned long x = r_sstatus();
  x &= ~SSTATUS_SPP; // clear SPP to 0 for user mode
  x |= SSTATUS_SPIE; // enable interrupts in user mode
  w_sstatus(x);

  // set S Exception Program Counter to the saved user pc.
  w_sepc(p->trapframe->epc);

  // tell trampoline.S the user page table to switch to.
  uint64 satp = MAKE_SATP(p->pagetable);

  // jump to userret in trampoline.S at the top of memory, which 
  // switches to the user page table, restores user registers,
  // and switches to user mode with sret.
  uint64 trampoline_userret = TRAMPOLINE + (userret - trampoline);
  ((void (*)(uint64))trampoline_userret)(satp);
}

// interrupts and exceptions from kernel code go here via kernelvec,
// on whatever the current kernel stack is.
void 
kerneltrap()
{
  int which_dev = 0;
  uint64 sepc = r_sepc();
  uint64 sstatus = r_sstatus();
  uint64 scause = r_scause();
  
  if((sstatus & SSTATUS_SPP) == 0)
    panic("kerneltrap: not from supervisor mode");
  if(intr_get() != 0)
    panic("kerneltrap: interrupts enabled");

  if((which_dev = devintr()) == 0){
    // interrupt or trap from an unknown source
    printf("scause=0x%lx sepc=0x%lx stval=0x%lx\n", scause, r_sepc(), r_stval());
    panic("kerneltrap");
  }

  // give up the CPU if this is a timer interrupt.
  if(which_dev == 2 && myproc() != 0)
    yield();

  // the yield() may have caused some traps to occur,
  // so restore trap registers for use by kernelvec.S's sepc instruction.
  w_sepc(sepc);
  w_sstatus(sstatus);
}

void
clockintr()
{
  if(cpuid() == 0){
    acquire(&tickslock);
    ticks++;
    wakeup(&ticks);
    release(&tickslock);
  }

  // ask for the next timer interrupt. this also clears
  // the interrupt request. 1000000 is about a tenth
  // of a second.
  w_stimecmp(r_time() + 1000000);
}

// check if it's an external interrupt or software interrupt,
// and handle it.
// returns 2 if timer interrupt,
// 1 if other device,
// 0 if not recognized.
int
devintr()
{
  uint64 scause = r_scause();

  if(scause == 0x8000000000000009L){
    // this is a supervisor external interrupt, via PLIC.

    // irq indicates which device interrupted.
    int irq = plic_claim();

    if(irq == UART0_IRQ){
      uartintr();
    } else if(irq == VIRTIO0_IRQ){
      virtio_disk_intr();
    } else if(irq){
      printf("unexpected interrupt irq=%d\n", irq);
    }

    // the PLIC allows each device to raise at most one
    // interrupt at a time; tell the PLIC the device is
    // now allowed to interrupt again.
    if(irq)
      plic_complete(irq);

    return 1;
  } else if(scause == 0x8000000000000005L){
    // timer interrupt.
    clockintr();
    return 2;
  } else {
    return 0;
  }
}
int mmaphandler(pagetable_t pagetable, uint64 fault_addr, uint64 vma_start,
                 uint64 file_off, struct file *file, uint prot)
{
  uint64 mem;
  int n;
  uint perm;
  pte_t *existing = walk(pagetable, fault_addr, 0);
  if(existing != 0 && (*existing & PTE_V)){
    // mappages() already grants every permission vma->prot allows on the
    // first fault, so a repeat fault on a valid PTE means the access
    // exceeds prot (e.g. a write to a PROT_READ-only mapping) — fatal.
    return -1;
  }

  mem=(uint64)kalloc();
  if(mem  == 0)
    return -1;
  if(fault_addr>=TRAPFRAME)
  {
    return -1;
  }
  memset((void*)mem, 0, PGSIZE);  // 先清空，避免檔案結尾不足一頁時殘留垃圾資料

  struct inode *ip = file->ip;
  begin_op();
  ilock(ip);
  n = readi(ip, 0, mem, file_off, PGSIZE);
  iunlock(ip);
  end_op();

  if(n < 0){
    kfree((void*)mem);
    return -1;
  }

  perm = PTE_U;
  if(prot & PROT_READ)  perm |= PTE_R;
  if(prot & PROT_WRITE) perm |= PTE_W|PTE_D;
   
  if(mappages(pagetable, fault_addr, PGSIZE, mem, perm) != 0){
    kfree((void*)mem);
    return -1;
  }

  return 0;
}
