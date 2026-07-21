# Superpage Management — Paper Summary

## What is a Superpage?

A superpage (huge page) is a large contiguous physical memory region (e.g., 2MB or 1GB) mapped as a single TLB entry instead of hundreds of 4KB entries. The benefit is fewer TLB misses and faster address translation for large working sets.

---

## The Five-Event Life Cycle

Every transparently managed superpage passes through five events. **How and when an OS groups these events determines its performance and memory footprint.**

| # | Event | Description |
|---|-------|-------------|
| 1 | Physical Allocation | Reserve contiguous physical frames |
| 2 | Preparation | Zero (or read from disk) the frames |
| 3 | Mapping Creation | Install the superpage PTE in the page table |
| 4 | Mapping Destruction | Remove the PTE (e.g., on partial free) |
| 5 | Physical Deallocation | Return frames to the free pool |

---

## Three Core Arguments

### 1. The Five-Event Framework Explains OS Differences
Linux and FreeBSD differ in performance, latency, and memory consumption **because they trigger and group the five events differently**, not because of unrelated implementation details.

### 2. Current Policies Are Flawed

#### Linux "Coupled / First-Touch" (events 1+2+3 happen together on first access)
- **Pro:** Immediate TLB benefit when contiguous memory is abundant.
- **Con:** Allocates and zeroes a full superpage even if only a few bytes are touched → **memory bloat**.
  - Sparse 30 GB touch → consumes full 30 GB DRAM (vs 0.2 GB with 4 KB pages).
  - Redis (Range-XL workload) → **78% more memory** than baseline 4 KB system.
  - `khugepaged` daemon scans partially freed regions and re-promotes them, undoing the app's `free()` calls.

#### Asynchronous "Out-of-Place" Promotion (Ingens, HawkEye)
- Delays physical allocation; promotes by copying base pages into a freshly allocated superpage frame.
- **Con:** Copying is expensive; never achieves in-place contiguity; reduces TLB benefit window.

### 3. Reservation-Based Speculative Allocation (Quicksilver) is Better

**Key idea:** reserve a superpage-sized physical region on first touch (event 1 is speculative), but install only a base-page PTE initially. Promote in-place once the region is fully prepared.

Combined policy components:
- **Speculative in-place allocation** → avoids out-of-place copy overhead.
- **Hybrid preparation** → incremental zeroing until a usage threshold, then bulk zeroing.
- **Proactive deallocation** → release reservation eagerly when the app frees memory (prevents bloat from `khugepaged`-like daemons).

Result: **matches or beats** Linux/FreeBSD/Ingens on performance while significantly reducing memory bloat.

---

## Evidence for Memory Bloat

| Experiment | Linux THP | Baseline (4 KB) |
|------------|-----------|-----------------|
| Sparse 30 GB anonymous touch | 30 GB DRAM | 0.2 GB |
| Redis Range-XL workload | +78% memory | baseline |
| App frees memory | `khugepaged` re-promotes freed regions | freed correctly |

---

## Limitations & Counter-Arguments

| Scenario | Limitation |
|----------|-----------|
| Abundant contiguous free memory | Linux coupled first-touch is actually **optimal** — immediate TLB benefit, no future faults |
| Very large pages (1 GB) or file-backed | Coupling causes **46 ms latency spikes** during preparation — unacceptable |
| Aggressive Sync-1 policy | Many small processes (e.g., `buildkernel`) cause excessive underutilized superpages → wasted contiguity, higher system time |
| Reservation systems (FreeBSD) | Mapping creation is delayed → some early TLB benefit is sacrificed |
| libc / hardware variance | ERMS memset optimizations and AMD TLB coalescing can mask or amplify OS policy effects |

---

## Key Takeaway

> The right superpage policy is **workload-dependent**. Quicksilver's reservation-based approach hits the best general-purpose tradeoff: in-place promotion eliminates copy overhead, hybrid zeroing avoids latency spikes, and proactive deallocation kills the bloat that plagues Linux THP.
