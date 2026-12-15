// Where things live in the 32-bit guest address space.
//
// 64-bit hosts reserve the whole 4 GiB and keep the original layout (heap at
// 256 MiB, VirtualAlloc pool, worker stacks, main stack under 2 GiB).
// 32-bit hosts (armeabi-v7a) cannot reserve that much contiguous space, so
// the same regions are packed into a 512 MiB window. Guest addresses beyond
// the window are never handed out on those builds.
#ifndef RECOMP_GUEST_LAYOUT_H
#define RECOMP_GUEST_LAYOUT_H

#if UINTPTR_MAX == 0xffffffffu
#define RECOMP_HOST32 1
#define GUEST_WINDOW         0x20000000u
#define GUEST_HEAP_BASE      0x01000000u
#define GUEST_HEAP_LIMIT     0x12000000u   // 272 MiB
#define GUEST_DATA_BASE      0x12000000u   // resource-only DLLs
#define GUEST_DATA_LIMIT     0x15000000u
#define GUEST_VM_START       0x15000000u   // VirtualAlloc
#define GUEST_VM_LIMIT       0x17000000u
#define GUEST_WORKER_BASE    0x17000000u
#define GUEST_WORKER_STRIDE  (16u << 20)
#define GUEST_WORKER_COUNT   8u
#define GUEST_STACK_TOP      0x1FF00000u
#define GUEST_PEB_ADDR       0x1FFC0000u
#define GUEST_TIB_ADDR       0x1FFD0000u
#else
#define GUEST_WINDOW         0x80000000u
#define GUEST_HEAP_BASE      0x10000000u
#define GUEST_HEAP_LIMIT     0x50000000u   // 0x50..0x53: module and ACM handle tokens
#define GUEST_DATA_BASE      0x54000000u
#define GUEST_DATA_LIMIT     0x58000000u
#define GUEST_VM_START       0x58000000u
#define GUEST_VM_LIMIT       0x60000000u
#define GUEST_WORKER_BASE    0x60000000u
#define GUEST_WORKER_STRIDE  (16u << 20)
#define GUEST_WORKER_COUNT   30u
#define GUEST_STACK_TOP      0x7F000000u
#define GUEST_PEB_ADDR       0x7FFC0000u
#define GUEST_TIB_ADDR       0x7FFD0000u
#endif

#endif
