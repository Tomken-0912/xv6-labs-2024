# Superpage Implementation — Bug Summary & Change Log

## File: `kernel/kalloc.c`

### Bug 1 — `freerange()`: Operator-precedence kills all superpage logic

**Broken code**
```c
if(p=(char*)SUPERPGROUNDUP((uint64)pa_start)==0)
```
C evaluates `==` before `=`, so the expression becomes:
```
p = ( (char*)SUPERPGROUNDUP(...) == 0 )   →  p = 0 or 1
```
Since `SUPERPGROUNDUP(end)` is never zero, the condition is always `false`,
and the `else` branch runs — which just does a plain `PGROUNDUP`. Every
superpage loop is dead code and never executes.

**Fix**
Split into two clearly-named loops:
```c
char *super_start = (char*)SUPERPGROUNDUP((uint64)pa_start);

// 4KB pages before the first 2MB boundary
for(; p + PGSIZE <= super_start; p += PGSIZE)
    kfree(p);

// 2MB superpages for the bulk of physical memory
for(; p + SUPERPGSIZE <= (char*)pa_end; p += SUPERPGSIZE)
    kfree_super(p);

// trailing 4KB pages
for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
```

---

### Bug 2 — `kfree()`: Corrupt-and-waste on every 2MB-aligned address

**Broken code**
```c
if((uint64)pa%(512*PGSIZE) == 0){
    memset(pa, 1, 512*PGSIZE);   // fills 2MB with junk!
    r = (struct run*)pa;
    r->next = kmem.freelist;     // puts a "2MB run" on the 4KB freelist
    kmem.freelist = r;
    return;
}
```
Two problems:
1. `memset(pa, 1, 512*PGSIZE)` during `freerange` overwrites the next 511
   pages that haven't been freed yet, filling them with garbage before `kfree`
   is called on each of them.
2. Adding a 2MB-sized run onto the 4KB freelist means `kalloc()` pops it and
   returns it as a 4KB page — the remaining 2MB − 4KB of physical memory is
   permanently lost, and the next allocator node pointer is corrupted.

**Fix**
Remove the superpage branch from `kfree()` entirely. `kfree()` now handles
strictly 4KB. A separate `kfree_super()` handles 2MB (with its own lock and
freelist `kmem_super`).

---

### Bug 3 — Missing `kalloc_super()` / `kfree_super()` and separate freelist

**Added**
```c
struct { struct spinlock lock; struct run *freelist; } kmem_super;

void  kfree_super(void *pa);   // returns 2MB block to kmem_super
void *kalloc_super(void);      // pops 2MB block from kmem_super
```
`kinit()` now initialises both locks before calling `freerange()`.

---

## File: `kernel/vm.c`

### Bug 4 — `walk()`: Multiple fatal errors

**Broken code**
```c
uint64_t *k;   // declared as k (lowercase)
...
K = kalloc(1024*1024*PGSIZE);  // K (uppercase!) — also kalloc takes NO args
if(k == 0) return 0;
return (*pte >> 10) << 29;     // returns uint64, function returns pte_t *
```
Problems:
- `K` vs `k` — different identifiers; `K` is undeclared → compile error.
- `kalloc(big_number)` — `kalloc` takes zero arguments; passing a size
  makes no sense and the size would allocate nothing meaningful.
- `return (*pte >> 10) << 29` — returns an integer cast to `pte_t *`,
  pointing to random physical memory, not to any PTE entry.
- The loop body referenced `pte` OUTSIDE the `for` scope (after the closing
  brace), so the second half of the original logic was unreachable.

**Fix** — Clean, 11-line implementation:
```c
pte_t *walk(pagetable_t pagetable, uint64 va, int alloc)
{
    if(va >= MAXVA) panic("walk");
    for(int level = 2; level > 0; level--) {
        pte_t *pte = &pagetable[PX(level, va)];
        if(*pte & PTE_V) {
            if(PTE_LEAF(*pte)) return pte;   // superpage — return early
            pagetable = (pagetable_t)PTE2PA(*pte);
        } else {
            if(!alloc || (pagetable = (pde_t*)kalloc()) == 0) return 0;
            memset(pagetable, 0, PGSIZE);
            *pte = PA2PTE(pagetable) | PTE_V;
        }
    }
    return &pagetable[PX(0, va)];
}
```
Key insight: the RISC-V hardware already treats a level-1 leaf PTE as a 2MB
superpage. `walk()` doesn't need to allocate huge memory — it just needs to
**detect** the leaf and return early.

---

### Bug 5 — `walkaddr()`: Wrong physical address for superpages

**The problem** (subtle, silent data corruption)

For a 2MB superpage at VA `super_base`, `PTE2PA(*pte)` returns the **2MB-aligned
base physical address**. But `copyout` / `copyin` loop 4KB at a time:
```c
va0 = PGROUNDDOWN(dstva);       // 4KB aligned
pa0 = walkaddr(pagetable, va0); // returned super_pa (base of 2MB)
memmove(pa0 + (dstva - va0), src, n);
```
`dstva - va0` is only the bottom 12 bits (page offset within 4KB).
The middle 9 bits — VPN[0], bits 20:12 — identify **which 4KB sub-page
within the 2MB** this VA belongs to. Without them, every read/write within
a superpage lands at an offset from the 2MB base instead of the correct
sub-page, silently corrupting data.

**Fix**
```c
pa = PTE2PA(*pte);
if(PTE_LEAF(*pte))
    pa += PX(0, va) << PGSHIFT;  // add VPN[0] * 4096
return pa;
```
`PX(0, va)` extracts bits 20:12 → the 4KB-page index within the 2MB block.
Multiplying by PGSIZE gives the byte offset of that sub-page from the base.

---

### Bug 6 — `freewalk()`: Recursive call eaten into a comment

**Broken code**
```c
uint64 child = PTE2PA(pte);
// ...long comment...freewalk((pagetable_t)child);   ← INSIDE the comment!
pagetable[i] = 0;
```
`freewalk((pagetable_t)child)` was accidentally embedded inside a comment
string. The function never recursed, so every level-1 and level-0 page-table
page was leaked on every process exit.

**Fix** — Restore the call:
```c
uint64 child = PTE2PA(pte);
freewalk((pagetable_t)child);
pagetable[i] = 0;
```

---

### Bug 7 — `uvmunmap()`: Step size never changed for superpages

**Broken code**
```c
int sz;
for(a = va; a < va + npages*PGSIZE; a += sz){
    sz = PGSIZE;   // sz is set but never changes
    ...
```
`sz` is always `PGSIZE`, so the loop steps 4KB at a time even over 2MB
superpages — calling `walk()` 512 times on the same level-1 PTE.
Also calls `kfree()` on the 2MB base address, which is wrong.

**Fix** — Check for a superpage first:
```c
for(a = va; a < va + npages*PGSIZE; ){
    uint64 pgsize = PGSIZE;
    if((a % SUPERPGSIZE) == 0) {
        pte_t *spte = walk_super(pagetable, a, 0);
        if(spte && (*spte & PTE_V) && PTE_LEAF(*spte)) {
            pte = spte;  pgsize = SUPERPGSIZE;  goto do_unmap;
        }
    }
    pte = walk(pagetable, a, 0);
  do_unmap:
    ...
    kfree_super(pa)  // or kfree(pa) based on pgsize
    a += pgsize;
}
```

---

### Bug 8 — `uvmcopy()`: Duplicate line, no superpage sub-page offset

**Broken code**
```c
int szinc;
for(i = 0; i < sz; i += szinc){
    szinc = PGSIZE;
    szinc = PGSIZE;    // ← duplicate; no superpage path
    pa = PTE2PA(*pte); // for a superpage PTE, this is always the 2MB base
```
When `walk(old, i, 0)` returns a level-1 superpage PTE (same PTE for all
512 sub-pages), `PTE2PA` always gives the 2MB base. Every 4KB iteration
copies from the same starting physical address — the first 4KB of the
superpage is copied 512 times.

**Fix** — Same VPN[0] offset trick as `walkaddr`:
```c
pa = PTE2PA(*pte);
if(PTE_LEAF(*pte))
    pa += PX(0, i) << PGSHIFT;  // offset to this 4KB within the 2MB
```

---

### New functions added to `vm.c`

| Function | Purpose |
|----------|---------|
| `walk_super(pagetable, va, alloc)` | Descends level 2 → level 1 only; returns the level-1 PTE slot for installing a 2MB mapping |
| `mappages_super(pagetable, va, size, pa, perm)` | Like `mappages()` but SUPERPGSIZE-aligned, uses `walk_super()` |

`uvmalloc()` was updated to try `kalloc_super()` + `mappages_super()` first
when the VA is 2MB-aligned and enough space remains.

---

## File: `kernel/defs.h`

Added under `#ifdef LAB_PGTBL`:
```c
void*  kalloc_super(void);
void   kfree_super(void *);
int    mappages_super(pagetable_t, uint64, uint64, uint64, int);
```
