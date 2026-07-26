#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "e1000_dev.h"

#define TX_RING_SIZE 16
static struct tx_desc tx_ring[TX_RING_SIZE] __attribute__((aligned(16)));
static char *tx_bufs[TX_RING_SIZE];

#define RX_RING_SIZE 16
static struct rx_desc rx_ring[RX_RING_SIZE] __attribute__((aligned(16)));
static char *rx_bufs[RX_RING_SIZE];

// remember where the e1000's registers live.
static volatile uint32 *regs;

struct spinlock e1000_lock;

// called by pci_init().
// xregs is the memory address at which the
// e1000's registers are mapped.
void
e1000_init(uint32 *xregs)
{
  int i;

  initlock(&e1000_lock, "e1000");

  regs = xregs;

  // Reset the device
  regs[E1000_IMS] = 0; // disable interrupts
  regs[E1000_CTL] |= E1000_CTL_RST;
  regs[E1000_IMS] = 0; // redisable interrupts
  __sync_synchronize();

  // [E1000 14.5] Transmit initialization
  memset(tx_ring, 0, sizeof(tx_ring));
  for (i = 0; i < TX_RING_SIZE; i++) {
    tx_ring[i].status = E1000_TXD_STAT_DD;
    tx_bufs[i] = 0;
  }
  regs[E1000_TDBAL] = (uint64) tx_ring;
  if(sizeof(tx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_TDLEN] = sizeof(tx_ring);
  regs[E1000_TDH] = regs[E1000_TDT] = 0;
  
  // [E1000 14.4] Receive initialization
  memset(rx_ring, 0, sizeof(rx_ring));
  for (i = 0; i < RX_RING_SIZE; i++) {
    rx_bufs[i] = kalloc();
    if (!rx_bufs[i])
      panic("e1000");
    rx_ring[i].addr = (uint64) rx_bufs[i];
  }
  regs[E1000_RDBAL] = (uint64) rx_ring;
  if(sizeof(rx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_RDH] = 0;
  regs[E1000_RDT] = RX_RING_SIZE - 1;
  regs[E1000_RDLEN] = sizeof(rx_ring);

  // filter by qemu's MAC address, 52:54:00:12:34:56
  regs[E1000_RA] = 0x12005452;
  regs[E1000_RA+1] = 0x5634 | (1<<31);
  // multicast table
  for (int i = 0; i < 4096/32; i++)
    regs[E1000_MTA + i] = 0;

  // transmitter control bits.
  regs[E1000_TCTL] = E1000_TCTL_EN |  // enable
    E1000_TCTL_PSP |                  // pad short packets
    (0x10 << E1000_TCTL_CT_SHIFT) |   // collision stuff
    (0x40 << E1000_TCTL_COLD_SHIFT);
  regs[E1000_TIPG] = 10 | (8<<10) | (6<<20); // inter-pkt gap

  // receiver control bits.
  regs[E1000_RCTL] = E1000_RCTL_EN | // enable receiver
    E1000_RCTL_BAM |                 // enable broadcast
    E1000_RCTL_SZ_2048 |             // 2048-byte rx buffers
    E1000_RCTL_SECRC;                // strip CRC
  
  // ask e1000 for receive interrupts.
  regs[E1000_RDTR] = 0; // interrupt after every received packet (no timer)
  regs[E1000_RADV] = 0; // interrupt after every packet (no timer)
  regs[E1000_IMS] = (1 << 7); // RXDW -- Receiver Descriptor Write Back
}

int
e1000_transmit(char *buf, int len)
{
  //
  // Your code here.
  //
  // buf contains an ethernet frame; program it into
  // the TX descriptor ring so that the e1000 sends it. Stash
  // a pointer so that it can be freed after send completes.
  //
  acquire(&e1000_lock); //avoid other to wirte the buffer
  uint32 tail=regs[E1000_TDT];
  
  if(len<0) //16 bit
  {  
    kfree(buf);
    release(&e1000_lock); // remberber to realease the lock 
    return -1 ;
  }
  struct tx_desc *p; 
  p=&tx_ring[tail]; 
  if((p->status&E1000_TXD_STAT_DD)==0) //dd set when e1000 card transmit the data
  {
    release(&e1000_lock);
    return -1 ;  //becuase last package may not transmit already,we shouldnt write to it 
  }
  if(tx_bufs[tail])
   { kfree(tx_bufs[tail]);}
  p->addr   = (uint64)buf;
  p->length = len;
  p->cso    = 0;
  p->cmd    = E1000_TXD_CMD_EOP | E1000_TXD_CMD_RS;
  p->css    = 0;
  p->special= 0;
  p->status = 0;
  tx_bufs[tail]=buf;
        tail+=1; 
        tail=tail%TX_RING_SIZE; //不需要 if判斷 朗廢 cyclE
        regs[E1000_TDT]=tail;
        release(&e1000_lock);
return 0;
}

static void
e1000_recv(void)
{
  while (1) {
    // RDT 是「已清空、硬體可寫」的最後一格,新資料在它後面一格
    uint32 index = (regs[E1000_RDT] + 1) % RX_RING_SIZE;

    // 檢查這格是否有新封包到達
    if ((rx_ring[index].status & E1000_RXD_STAT_DD) == 0) {
      // 沒有新封包了,結束
      return;
    }

    // 有新封包 → 把目前這格對應的 buffer 交給上層協定處理
    // rx_bufs[index] 是「舊的、已經收到資料的」buffer
    net_rx(rx_bufs[index], rx_ring[index].length);

    // 因為上面那塊 buffer 的所有權已經交給 net_rx 了,
    // 這格 descriptor 必須換上一塊全新的 buffer,才能繼續給硬體用
    char *new_buf = kalloc();
    if (new_buf == 0) {
      // 配置失敗,先不處理這個封包,直接結束(避免 descriptor 沒有合法 buffer)
      return;
    }

    rx_ring[index].addr   = (uint64)new_buf;  // 新 buffer 的位址填進 descriptor
    rx_ring[index].status = 0;                // 清空 status,代表這格重新可用
    rx_bufs[index] = new_buf;                 // 更新自己維護的紀錄,下次才知道這格對應哪個 buffer

    // 告訴硬體:這格(index)我已經處理好、補上新 buffer 了,你可以用
    regs[E1000_RDT] = index;
  }
}

void
e1000_intr(void)
{
  // tell the e1000 we've seen this interrupt;
  // without this the e1000 won't raise any
  // further interrupts.
  regs[E1000_ICR] = 0xffffffff;

  e1000_recv();
}
