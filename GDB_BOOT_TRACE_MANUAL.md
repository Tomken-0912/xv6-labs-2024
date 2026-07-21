# GDB Boot Trace Manual — xv6 RISC-V

A step-by-step reference for tracing xv6's boot sequence from the very
first instruction all the way through `main()`, using QEMU + GDB.

---

## How xv6 Boots (The Big Picture)

```
QEMU loads kernel at 0x80000000
        │
        ▼
  _entry  (kernel/entry.S)
    • sets up one 4096-byte stack per CPU hart
    • calls start()
        │
        ▼
  start() (kernel/start.c)
    • machine mode (M-mode)
    • configures privilege levels, delegates interrupts
    • sets mepc = main        ← "return address" for mret
    • executes  mret
        │
        ▼
  main()  (kernel/main.c)
    • supervisor mode (S-mode)  ← CPU 0 does all init
    • consoleinit / kinit / kvminit / procinit / ...
    • userinit() — first user process
    • scheduler() — never returns
```

---

## Prerequisites

| Tool | Check command |
|------|---------------|
| QEMU RISC-V | `qemu-system-riscv64 --version` |
| GDB multiarch | `gdb-multiarch --version` |
| RISC-V toolchain | `riscv64-linux-gnu-objdump --version` |

---

## Step 1 — Build xv6 with Debug Symbols

```bash
# In the xv6-labs-2024 directory
make clean
make
```

The Makefile already compiles with `-ggdb -gdwarf-2 -fno-omit-frame-pointer`,
so the resulting `kernel/kernel` ELF contains full debug info.

---

## Step 2 — Terminal Layout

You need **two terminals** open in the same directory:

```
┌──────────────────────────────┐   ┌──────────────────────────────┐
│  Terminal A                  │   │  Terminal B                  │
│  (QEMU — the "machine")      │   │  (GDB — the debugger)        │
└──────────────────────────────┘   └──────────────────────────────┘
```

---

## Step 3 — Terminal A: Start QEMU in Debug Mode

```bash
make qemu-gdb
```

What this does internally:
```
qemu-system-riscv64 \
    -machine virt -bios none -kernel kernel/kernel \
    -m 128M -smp 3 -nographic \
    -S \                      ← STOP before executing the first instruction
    -gdb tcp::26000           ← listen for GDB on port 26000
```

You will see:
```
*** Now run 'gdb' in another window.
```
QEMU is now frozen at address `0x80000000` (the very first instruction).

---

## Step 4 — Terminal B: Attach GDB

The project generates `.gdbinit` automatically. It sets the architecture,
connects to QEMU, and loads symbols from `kernel/kernel`.

**One-time setup — trust the project `.gdbinit`:**

GDB refuses to auto-load `.gdbinit` from arbitrary directories by default
(a security feature). Without this step GDB starts but does **not** connect
to QEMU. Add the safe-path once to your home `~/.gdbinit`:

```bash
echo "add-auto-load-safe-path $(pwd)/.gdbinit" >> ~/.gdbinit
```

Or to allow all projects at once:

```bash
echo "set auto-load safe-path /" >> ~/.gdbinit
```

**Then start GDB:**

```bash
gdb-multiarch
```

With the safe-path set, GDB reads `.gdbinit` (which runs
`target remote 127.0.0.1:26000`) and connects automatically. You should see:

```
Remote debugging using 127.0.0.1:26000
0x0000000000001000 in ?? ()
```

If the safe-path is **not** configured you will instead see a warning like:
```
warning: File ".gdbinit" auto-loading has been declined by your `auto-load safe-path'
```
In that case either add the safe-path above, or connect manually inside GDB:
```gdb
(gdb) target remote 127.0.0.1:26000
(gdb) symbol-file kernel/kernel
```

The PC starts at `0x1000` — that is QEMU's internal ROM that eventually
jumps to `0x80000000` (`_entry`).

---

## Step 5 — Set Breakpoints

Set all three entry points before running:

```gdb
(gdb) b _entry
(gdb) b start
(gdb) b main
```

You should see GDB confirm each breakpoint with a source file and line number.

---

## Step 6 — Run to `_entry`

```gdb
(gdb) c
```

GDB stops at `_entry` in `kernel/entry.S`.

### What to look at

```gdb
# Show where you are in assembly
(gdb) layout asm

# Show all registers
(gdb) info registers

# Inspect the stack pointer — it's 0 at this point (not yet set up)
(gdb) p $sp

# Disassemble the function
(gdb) disas _entry
```

**What entry.S does:**

```asm
_entry:
    la sp, stack0          # load address of stack0 array
    li a0, 1024*4          # 4096 bytes per hart
    csrr a1, mhartid       # read hardware hart ID → a1
    addi a1, a1, 1
    mul a0, a0, a1         # offset = (hartid+1) * 4096
    add sp, sp, a0         # sp = stack0 + offset  (stack grows down)
    call start             # jump to start() in start.c
```

Step through line by line:

```gdb
(gdb) si     # step one machine instruction
(gdb) si
(gdb) p $sp  # after 'add sp,sp,a0' — stack is now valid
```

---

## Step 7 — Run to `start()`

```gdb
(gdb) c
```

GDB stops at `start()` in `kernel/start.c`.

### Useful commands here

```gdb
# Switch to source view
(gdb) layout src

# Step one C line at a time
(gdb) n

# Step INTO a function call
(gdb) s

# Print a C expression
(gdb) p/x r_mstatus()     # current machine-status register (hex)
```

**Key lines to watch:**

| Line in start.c | What happens |
|-----------------|--------------|
| `w_mepc((uint64)main)` | Sets the M-mode "exception PC" to `main`'s address |
| `w_satp(0)` | Disables virtual memory (raw physical addresses) |
| `w_medeleg(0xffff)` | Delegates all exceptions to S-mode |
| `asm volatile("mret")` | Drops privilege M→S, jumps to `mepc` = `main` |

Check what address `main` has:

```gdb
(gdb) p main
(gdb) p/x (uint64)main
```

After `mret` executes, the CPU is in S-mode and the PC is now `main`.

---

## Step 8 — Run to `main()`

```gdb
(gdb) c
```

GDB stops at `main()` in `kernel/main.c`.

### Trace each initialization step

Use `n` (next) to step through each init call, then `s` (step) to descend
into any one you want to inspect more closely.

```gdb
(gdb) n      # consoleinit()
(gdb) n      # printfinit()
(gdb) n      # printf(...)
(gdb) n      # kinit()
(gdb) s      # step INTO kinit to see free-list setup
```

### Useful inspection commands inside `main()`

```gdb
# Current CPU id (should be 0 on boot)
(gdb) p cpuid()

# Watch the 'started' flag flip from 0 → 1
(gdb) watch started

# Show the call stack at any point
(gdb) bt

# Print a local/global variable
(gdb) p kmem           # after kinit() — kernel memory allocator struct

# Examine memory at an address (16 hex words)
(gdb) x/16xg 0x80000000
```

---

## Step 9 — Useful GDB Commands Quick Reference

### Navigation

| Command | Short | Meaning |
|---------|-------|---------|
| `continue` | `c` | Run until next breakpoint |
| `next` | `n` | Next C line (don't enter calls) |
| `step` | `s` | Next C line (enter calls) |
| `stepi` | `si` | Single machine instruction |
| `nexti` | `ni` | Single machine instruction (no descend) |
| `finish` | `fin` | Run until current function returns |

### Breakpoints & Watchpoints

| Command | Meaning |
|---------|---------|
| `b main` | Break at function `main` |
| `b kernel/main.c:19` | Break at specific line |
| `b *0x80000000` | Break at raw address |
| `watch started` | Break when variable `started` changes |
| `info breakpoints` | List all breakpoints |
| `delete 2` | Delete breakpoint #2 |

### Inspection

| Command | Meaning |
|---------|---------|
| `info registers` | All registers |
| `p $pc` | Program counter |
| `p $sp` | Stack pointer |
| `p/x expr` | Print expression in hex |
| `p *ptr` | Dereference pointer |
| `x/16xg 0x8000000` | Examine 16 × 8-byte hex words |
| `bt` | Backtrace (call stack) |
| `frame 2` | Switch to stack frame #2 |
| `list` | Show source around current line |
| `disas` | Disassemble current function |

### Display Layouts (TUI mode)

```gdb
(gdb) layout src     # source code
(gdb) layout asm     # assembly
(gdb) layout regs    # registers + source
(gdb) Ctrl-x a       # toggle TUI on/off
```

---

## Step 10 — Recommended Trace Session (Full Script)

Copy-paste this into GDB for a guided walkthrough of the entire boot:

```gdb
# --- connect happens via .gdbinit automatically ---

# 1. Set all boot breakpoints
b _entry
b start
b main
b userinit

# 2. Trace _entry
c
info registers
disas _entry

# 3. Trace start()
c
layout src
n
n
n
p/x r_mepc()        # should equal address of main after w_mepc()

# 4. Trace main()
c
layout src
watch started       # will fire when CPU0 sets started = 1
n                   # consoleinit
n                   # printfinit
n                   # kinit
n                   # kvminit
n                   # kvminithart
n                   # procinit
n                   # trapinit
n                   # trapinithart
n                   # plicinit
n                   # plicinithart
n                   # binit
n                   # iinit
n                   # fileinit
n                   # virtio_disk_init
n                   # userinit  ← first user process created here

# 5. Inspect first process
p *proc             # print the process table entry
bt                  # show call stack

# 6. Let it run to scheduler
c
```

---

## Common Problems

| Symptom | Cause | Fix |
|---------|-------|-----|
| `Connection refused` | QEMU not started first | Run `make qemu-gdb` in Terminal A first |
| `Cannot find symbol main` | Wrong binary loaded | Check `.gdbinit` loads `kernel/kernel` |
| Breakpoint never hits | Stale build | `make clean && make` |
| `0x0000000000001000 in ??` | Normal — that is QEMU ROM | Just `c` or set breakpoint at `_entry` |
| `.gdbinit auto-loading declined` | GDB safe-path not set | Add `add-auto-load-safe-path <path>/.gdbinit` to `~/.gdbinit`, or connect manually with `target remote 127.0.0.1:26000` |
| GDB shows wrong source lines | Optimisation mismatch | Ensure `-O` not `-O2`; `-ggdb` is already in Makefile |
| `si` never leaves `_entry` | Compressed instructions | `.gdbinit` already sets `riscv use-compressed-breakpoints yes` |

---

## Key Files for Further Study

| File | Role |
|------|------|
| [kernel/entry.S](kernel/entry.S) | Very first code, sets up stack |
| [kernel/start.c](kernel/start.c) | Machine-mode init, calls `main` via `mret` |
| [kernel/main.c](kernel/main.c) | Supervisor-mode init sequence |
| [kernel/vm.c](kernel/vm.c) | Virtual memory (`kvminit`, `kvminithart`) |
| [kernel/proc.c](kernel/proc.c) | Process table (`procinit`, `userinit`, `scheduler`) |
| [kernel/memlayout.h](kernel/memlayout.h) | Physical/virtual address map |
| [.gdbinit](.gdbinit) | Auto-generated GDB startup script |
| [Makefile](Makefile) | `make qemu-gdb` target |
