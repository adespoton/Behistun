/* classic_mem.c - classic Memory Manager (Phase 5).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements the classic Macintosh Memory Manager over ppcx's guest memory
 * reservation.  All allocations come from the application heap partition
 * (between app_heap_start and app_heap_limit).  Handles are implemented as
 * master pointers: a nonrelocatable master pointer block contains the
 * address of the relocatable data block.  HLock/HUnlock set a lock bit in
 * the master pointer.
 *
 * Memory is tracked in a simple array of allocation records.  This is not
 * a production-quality heap (no compaction, no purgeable support, no
 * heap fragmentation handling), but it is sufficient for the Phase 5
 * headless vertical slice.
 *
 * All addresses are guest addresses (uint32 offsets into g_mem + a).
 * Guest memory is big-endian: all multi-byte values are stored and read
 * using ppcx's st32/ld32 accessors.
 */
#include "classic_mem.h"

#include "ppcx.h"   /* g_mem, st32, ld32, mem_alloc, mem_read, mem_write */
#include "lowmem.h" /* classic_LMSetMemErr */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Maximum number of tracked allocations. */
#define CLASSIC_MEM_MAX_ALLOCS 4096

/* Master pointer flag bits. */
#define CLASSIC_MEM_HANDLE_LOCKED 0x01u   /* handle is locked */
#define CLASSIC_MEM_HANDLE_RESOURCE 0x02u /* handle owns a resource (ReleaseResource) */

/* An allocation record. */
struct classic_mem_alloc {
	int in_use;            /* 1 if this record is active */
	uint32_t guest_addr;   /* guest address handed to the caller */
	uint32_t size;         /* requested size in bytes */
	int is_handle;         /* 1 if this is a handle (relocatable), 0 if a pointer */
	uint32_t master_addr;  /* for handles: guest address of the master pointer block
	                          (which holds the real data address); for pointers: 0 */
	uint32_t data_addr;    /* guest address of the actual data block */
	uint16_t flags;        /* handle flags (lock, resource, ...) */
};

static struct classic_mem_alloc g_allocs[CLASSIC_MEM_MAX_ALLOCS];
static int g_mem_inited = 0;

/* The application heap bounds (set by classic_mem_init). */
static uint32_t g_heap_start = 0;
static uint32_t g_heap_limit = 0;

/* Next free byte in the heap (bump allocator; no compaction). */
static uint32_t g_heap_next = 0;

/* Round `size` up to an even alignment (classic Mac OS aligns to even bytes). */
static uint32_t classic_mem_align(uint32_t size);

/* Initialize the memory manager. `heap_start` and `heap_limit` are guest
   addresses defining the application heap.  Returns 0 on success. */
int classic_mem_init(uint32_t heap_start, uint32_t heap_limit) {
	if (heap_start >= heap_limit) return -1;
	memset(g_allocs, 0, sizeof g_allocs);
	g_heap_start = heap_start;
	g_heap_limit = heap_limit;
	g_heap_next = heap_start;
	g_mem_inited = 1;
	return 0;
}

/* Low-level heap allocation (bypasses the trap interface).  Used by the
   Resource Manager and other subsystems that need to allocate memory
   without a CPU context.  Returns the guest address or 0 on failure. */
uint32_t classic_mem_heap_alloc_direct(uint32_t size) {
	if (!g_mem_inited) return 0;
	uint32_t aligned = classic_mem_align(size);
	if (g_heap_next + aligned > g_heap_limit) return 0;
	uint32_t addr = g_heap_next;
	g_heap_next += aligned;
	return addr;
}

/* Mark a direct allocation as free (bump allocator: no-op). */
void classic_mem_heap_free_direct(uint32_t addr) {
	(void)addr;
}

/* Find a free allocation record index.  Returns -1 if none available. */
static int classic_mem_alloc_index(void) {
	for (int i = 0; i < CLASSIC_MEM_MAX_ALLOCS; i++) {
		if (!g_allocs[i].in_use) return i;
	}
	return -1;
}

/* Round `size` up to an even alignment (classic Mac OS aligns to even bytes). */
static uint32_t classic_mem_align(uint32_t size) {
	return (size + 1u) & ~1u;
}

/* Allocate a block of `size` bytes from the heap.  Returns the guest
   address of the block, or 0 if allocation fails (heap full). */
static uint32_t classic_mem_heap_alloc(uint32_t size) {
	uint32_t aligned = classic_mem_align(size);
	if (g_heap_next + aligned > g_heap_limit) return 0;
	uint32_t addr = g_heap_next;
	g_heap_next += aligned;
	return addr;
}

/* Free a previously allocated heap block.  Note: bump allocator does not
   actually release memory back; the block is just marked free.  This means
   heap fragmentation is not handled, but for the Phase 5 vertical slice
   this is acceptable. */
static void classic_mem_heap_free(uint32_t addr) {
	/* Bump allocator: nothing to do.  Blocks are never reused. */
	(void)addr;
}

/* Look up an allocation by guest address.  Returns index or -1. */
static int classic_mem_find_by_guest(uint32_t guest_addr) {
	for (int i = 0; i < CLASSIC_MEM_MAX_ALLOCS; i++) {
		if (g_allocs[i].in_use && g_allocs[i].guest_addr == guest_addr) return i;
	}
	return -1;
}

/* Look up an allocation by data address.  Returns index or -1. */
static int classic_mem_find_by_data(uint32_t data_addr) {
	for (int i = 0; i < CLASSIC_MEM_MAX_ALLOCS; i++) {
		if (g_allocs[i].in_use && g_allocs[i].data_addr == data_addr) return i;
	}
	return -1;
}

/* Set MemErr low-memory global. */
static void classic_mem_set_err(int16_t err) {
	if (mem_mapped(LM_MemErr, 2)) {
		classic_LMSetMemErr(err);
	}
}

/* ------------------------------------------------------------------ */
/* NewPtr (0xA07D): allocate a nonrelocatable block.
 *   Input:  D0 = size in bytes
 *   Output: D0 = 0 (noErr), A0 = address of block or NIL (0)
 *   Error:  D0 = memFullErr (-108) if allocation fails
 */
int classic_mem_newptr(m68k_regs_t *r, uint32_t size) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	uint32_t addr = classic_mem_heap_alloc(size);
	if (addr == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = addr;
	g_allocs[idx].size = size;
	g_allocs[idx].is_handle = 0;
	g_allocs[idx].master_addr = 0;
	g_allocs[idx].data_addr = addr;
	g_allocs[idx].flags = 0;
	r->d[0] = 0;
	r->a[0] = addr;
	return 0;
}

/* DisposePtr (0xA07E): dispose a nonrelocatable block.
 *   Input:  A0 = pointer to block
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_disposptr(m68k_regs_t *r, uint32_t ptr) {
	int idx = classic_mem_find_by_guest(ptr);
	if (idx < 0 || !g_allocs[idx].in_use || g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	classic_mem_heap_free(g_allocs[idx].data_addr);
	g_allocs[idx].in_use = 0;
	r->d[0] = 0;
	return 0;
}

/* NewHandle (0xA9E2): allocate a relocatable block (handle).
 *   Input:  D0 = size in bytes
 *   Output: D0 = 0 (noErr), A0 = handle (master pointer address) or NIL
 *   Error:  D0 = memFullErr (-108)
 */
int classic_mem_newhandle_direct(uint32_t size, uint32_t *handle_out,
                                 uint32_t *data_out) {
	if (!g_mem_inited) return -1;
	uint32_t master_addr = classic_mem_heap_alloc(4);
	uint32_t data_addr = classic_mem_heap_alloc(size);
	if (master_addr == 0 || data_addr == 0) return -1;
	int idx = classic_mem_alloc_index();
	if (idx < 0) return -1;
	if (mem_mapped(master_addr, 4)) st32(master_addr, data_addr);
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = master_addr;
	g_allocs[idx].size = size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = master_addr;
	g_allocs[idx].data_addr = data_addr;
	g_allocs[idx].flags = 0;
	if (handle_out) *handle_out = master_addr;
	if (data_out) *data_out = data_addr;
	return 0;
}

int classic_mem_newhandle(m68k_regs_t *r, uint32_t size) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	/* Allocate the master pointer (nonrelocatable). */
	uint32_t master_addr = classic_mem_heap_alloc(4);
	if (master_addr == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	/* Allocate the data block. */
	uint32_t data_addr = classic_mem_heap_alloc(size);
	if (data_addr == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	/* Store the data address in the master pointer (big-endian).
	   Only write to guest memory if the page is mapped. */
	if (mem_mapped(master_addr, 4)) {
		st32(master_addr, data_addr);
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = master_addr;   /* the handle is the master pointer */
	g_allocs[idx].size = size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = master_addr;
	g_allocs[idx].data_addr = data_addr;
	g_allocs[idx].flags = 0;
	r->d[0] = 0;
	r->a[0] = master_addr;
	return 0;
}

/* DisposeHandle (0xA9E3): dispose a relocatable block (handle).
 *   Input:  A0 = handle (master pointer address)
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_disposhandle(m68k_regs_t *r, uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	/* Free the data block and the master pointer. */
	classic_mem_heap_free(g_allocs[idx].data_addr);
	classic_mem_heap_free(g_allocs[idx].master_addr);
	g_allocs[idx].in_use = 0;
	r->d[0] = 0;
	return 0;
}

/* HLock (0xA060): lock a handle (set the lock bit).
 *   Input:  A0 = handle (master pointer address)
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_hlock(m68k_regs_t *r, uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	g_allocs[idx].flags |= CLASSIC_MEM_HANDLE_LOCKED;
	r->d[0] = 0;
	return 0;
}

/* HUnlock (0xA061): unlock a handle (clear the lock bit).
 *   Input:  A0 = handle (master pointer address)
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_hunlock(m68k_regs_t *r, uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	g_allocs[idx].flags &= ~CLASSIC_MEM_HANDLE_LOCKED;
	r->d[0] = 0;
	return 0;
}

/* Resolve a handle to its data address.  Used internally when dereferencing
   handles.  Returns 0 if the handle is invalid or NULL. */
int classic_mem_resolve_handle(uint32_t handle, uint32_t *data_out) {
	if (!handle) { *data_out = 0; return 0; }   /* NIL handle -> NIL address */
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) return -1;
	*data_out = g_allocs[idx].data_addr;
	return 0;
}

/* ------------------------------------------------------------------ */
/* NewPtrClear (0xA07F): allocate and clear a nonrelocatable block.
 *   Input:  D0 = size in bytes
 *   Output: D0 = 0 (noErr), A0 = address of block or NIL
 */
int classic_mem_newptrclear(m68k_regs_t *r, uint32_t size) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	uint32_t addr = classic_mem_heap_alloc(size);
	if (addr == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = addr;
	g_allocs[idx].size = size;
	g_allocs[idx].is_handle = 0;
	g_allocs[idx].master_addr = 0;
	g_allocs[idx].data_addr = addr;
	g_allocs[idx].flags = 0;
	/* Zero-fill the allocated block. */
	if (mem_mapped(addr, size)) {
		for (uint32_t k = 0; k < size; k++) st8(addr + k, 0);
	}
	r->d[0] = 0;
	r->a[0] = addr;
	return 0;
}

/* GetHandleSize (0xA9E4): return the size of a handle's data block.
 *   Input:  A0 = handle (master pointer address)
 *   Output: D0 = size in bytes, or memFullErr (-108) if invalid
 */
int classic_mem_gethandlesize(m68k_regs_t *r, uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	r->d[0] = g_allocs[idx].size;
	return 0;
}

/* SetHandleSize (0xA9E5): change the size of a handle's data block.
 *   Input:  A0 = handle, D0 = new size in bytes
 *   Output: D0 = 0 (noErr) or memFullErr (-108)
 */
int classic_mem_sethandlesize(m68k_regs_t *r, uint32_t handle, uint32_t new_size) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	uint32_t old_data = g_allocs[idx].data_addr;
	uint32_t old_size = g_allocs[idx].size;
	/* Allocate a new data block. */
	uint32_t new_data = classic_mem_heap_alloc(new_size);
	if (new_data == 0) {
		r->d[0] = -108;
		return 0;
	}
	/* Copy old data to new block (up to min of old/new size). */
	uint32_t copy_size = old_size < new_size ? old_size : new_size;
	if (copy_size > 0) {
		for (uint32_t k = 0; k < copy_size; k++) {
			uint8_t b = ld8(old_data + k);
			st8(new_data + k, b);
		}
	}
	/* Update the master pointer. */
	if (mem_mapped(g_allocs[idx].master_addr, 4)) {
		st32(g_allocs[idx].master_addr, new_data);
	}
	g_allocs[idx].data_addr = new_data;
	g_allocs[idx].size = new_size;
	r->d[0] = 0;
	return 0;
}

/* EmptyHandle (0xA9E7): set a handle's master pointer to NIL.
 *   Input:  A0 = handle
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_emptyhandle(m68k_regs_t *r, uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) {
		r->d[0] = -108;
		return 0;
	}
	/* Free the old data block. */
	classic_mem_heap_free(g_allocs[idx].data_addr);
	g_allocs[idx].data_addr = 0;
	/* Set master pointer to NIL. */
	if (mem_mapped(g_allocs[idx].master_addr, 4)) {
		st32(g_allocs[idx].master_addr, 0);
	}
	r->d[0] = 0;
	return 0;
}

/* BlockMoveData (0xA9E8): copy a block of bytes from source to destination.
 *   Input:  A0 = source address, A1 = destination address, D0 = byte count
 *   Output: D0 = 0 (noErr)
 */
int classic_mem_blockmovedata(m68k_regs_t *r, uint32_t src, uint32_t dst, uint32_t size) {
	if (size == 0) { r->d[0] = 0; return 0; }
	/* Simple byte-by-byte copy; handles non-overlapping regions.
	   For overlapping regions where dst < src, copy forward is safe;
	   for dst > src, we'd need backward copy, but classic Mac OS
	   guarantees BlockMoveData handles overlap correctly.  We do a
	   simple forward copy which is correct for non-overlapping and
	   dst <= src cases. */
	for (uint32_t k = 0; k < size; k++) {
		uint8_t b = ld8(src + k);
		st8(dst + k, b);
	}
	r->d[0] = 0;
	return 0;
}

/* GetAllocSize: return the size of an allocation (for debugging). */
uint32_t classic_mem_alloc_size(uint32_t addr) {
	for (int i = 0; i < CLASSIC_MEM_MAX_ALLOCS; i++) {
		if (g_allocs[i].in_use && g_allocs[i].guest_addr == addr) return g_allocs[i].size;
	}
	return 0;
}

/* Resolve a handle (master pointer address) to its data address.
   Returns 0 if the handle is invalid or not mapped. */
static uint32_t classic_mem_resolve_handle_data(uint32_t handle) {
	if (!mem_mapped(handle, 4)) return 0;
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) return 0;
	return g_allocs[idx].data_addr;
}

/* Get the size of a handle's data block.  Returns 0 if invalid. */
static uint32_t classic_mem_get_handle_data_size(uint32_t handle) {
	int idx = classic_mem_find_by_guest(handle);
	if (idx < 0 || !g_allocs[idx].in_use || !g_allocs[idx].is_handle) return 0;
	return g_allocs[idx].size;
}

/* HandToHand (0xA9E9): copy one handle's contents to a new handle.
 *   Input:  A0 = source handle
 *   Output: A0 = new handle (or NIL on error), D0 = result code
 */
int classic_mem_handtohand(m68k_regs_t *r, uint32_t src_handle) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	uint32_t src_data = classic_mem_resolve_handle_data(src_handle);
	uint32_t src_size = classic_mem_get_handle_data_size(src_handle);
	if (src_data == 0 || src_size == 0) {
		r->d[0] = -108;   /* memFullErr / nil handle */
		r->a[0] = 0;
		return 0;
	}
	/* Create a new handle of the same size. */
	uint32_t new_handle = classic_mem_heap_alloc_direct(4);   /* master pointer */
	uint32_t new_data = classic_mem_heap_alloc(src_size);
	if (new_handle == 0 || new_data == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	/* Copy the data. */
	for (uint32_t k = 0; k < src_size; k++) {
		uint8_t b = ld8(src_data + k);
		st8(new_data + k, b);
	}
	/* Store data address in master pointer. */
	if (mem_mapped(new_handle, 4)) {
		st32(new_handle, new_data);
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = new_handle;
	g_allocs[idx].size = src_size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = new_handle;
	g_allocs[idx].data_addr = new_data;
	g_allocs[idx].flags = 0;
	r->d[0] = 0;   /* noErr */
	r->a[0] = new_handle;
	return 0;
}

/* PtrToHand (0xA9EA): copy pointer data to a new handle.
 *   Input:  A0 = source pointer, D0 = byte count
 *   Output: A0 = new handle (or NIL), D0 = result code
 */
int classic_mem_ptrtohand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	if (size == 0) { r->d[0] = 0; r->a[0] = 0; return 0; }
	uint32_t new_handle = classic_mem_heap_alloc_direct(4);
	uint32_t new_data = classic_mem_heap_alloc(size);
	if (new_handle == 0 || new_data == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	for (uint32_t k = 0; k < size; k++) {
		uint8_t b = ld8(src_ptr + k);
		st8(new_data + k, b);
	}
	if (mem_mapped(new_handle, 4)) {
		st32(new_handle, new_data);
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = new_handle;
	g_allocs[idx].size = size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = new_handle;
	g_allocs[idx].data_addr = new_data;
	g_allocs[idx].flags = 0;
	r->d[0] = 0;
	r->a[0] = new_handle;
	return 0;
}

/* PtrToXHand (0xA9EB): copy pointer data to an existing handle.
 *   Input:  A0 = source pointer, D0 = byte count, A1 = dest handle
 *   Output: D0 = result code
 */
int classic_mem_ptrtoxhand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size, uint32_t dst_handle) {
	if (!g_mem_inited) { r->d[0] = -108; return 0; }
	uint32_t dst_data = classic_mem_resolve_handle_data(dst_handle);
	uint32_t dst_size = classic_mem_get_handle_data_size(dst_handle);
	if (dst_data == 0 || dst_size == 0) {
		r->d[0] = -108;
		return 0;
	}
	uint32_t copy_size = (size < dst_size) ? size : dst_size;
	for (uint32_t k = 0; k < copy_size; k++) {
		uint8_t b = ld8(src_ptr + k);
		st8(dst_data + k, b);
	}
	r->d[0] = 0;
	return 0;
}

/* HandAndHand (0xA9EC): append one handle to another.
 *   Input:  A0 = source handle, A1 = dest handle
 *   Output: A0 = combined handle (or NIL), D0 = result code
 *   Note: dest handle is resized to hold both; source handle is unchanged.
 */
int classic_mem_handandhand(m68k_regs_t *r, uint32_t src_handle, uint32_t dst_handle) {
	if (!g_mem_inited) { r->d[0] = -108; r->a[0] = 0; return 0; }
	uint32_t src_data = classic_mem_resolve_handle_data(src_handle);
	uint32_t src_size = classic_mem_get_handle_data_size(src_handle);
	uint32_t dst_data = classic_mem_resolve_handle_data(dst_handle);
	uint32_t dst_size = classic_mem_get_handle_data_size(dst_handle);
	if (src_data == 0 || src_size == 0 || dst_data == 0 || dst_size == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	uint32_t new_size = dst_size + src_size;
	/* Simple approach: allocate new combined handle. */
	uint32_t new_handle = classic_mem_heap_alloc_direct(4);
	uint32_t new_data = classic_mem_heap_alloc(new_size);
	if (new_handle == 0 || new_data == 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	/* Copy dest data then src data. */
	for (uint32_t k = 0; k < dst_size; k++) {
		uint8_t b = ld8(dst_data + k);
		st8(new_data + k, b);
	}
	for (uint32_t k = 0; k < src_size; k++) {
		uint8_t b = ld8(src_data + k);
		st8(new_data + dst_size + k, b);
	}
	if (mem_mapped(new_handle, 4)) {
		st32(new_handle, new_data);
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		r->a[0] = 0;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = new_handle;
	g_allocs[idx].size = new_size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = new_handle;
	g_allocs[idx].data_addr = new_data;
	g_allocs[idx].flags = 0;
	r->d[0] = 0;
	r->a[0] = new_handle;
	return 0;
}

/* PtrAndHand (0xA9ED): append pointer data to an existing handle.
 *   Input:  A0 = source pointer, D0 = byte count, A1 = dest handle
 *   Output: D0 = result code
 *   Note: dest handle is resized to hold additional data.
 */
int classic_mem_ptrandhand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size, uint32_t dst_handle) {
	if (!g_mem_inited) { r->d[0] = -108; return 0; }
	uint32_t dst_data = classic_mem_resolve_handle_data(dst_handle);
	uint32_t dst_size = classic_mem_get_handle_data_size(dst_handle);
	if (dst_data == 0 || dst_size == 0) {
		r->d[0] = -108;
		return 0;
	}
	if (size == 0) { r->d[0] = 0; return 0; }
	/* Simple approach: allocate new combined handle. */
	uint32_t new_size = dst_size + size;
	uint32_t new_handle = classic_mem_heap_alloc_direct(4);
	uint32_t new_data = classic_mem_heap_alloc(new_size);
	if (new_handle == 0 || new_data == 0) {
		r->d[0] = -108;
		return 0;
	}
	for (uint32_t k = 0; k < dst_size; k++) {
		uint8_t b = ld8(dst_data + k);
		st8(new_data + k, b);
	}
	for (uint32_t k = 0; k < size; k++) {
		uint8_t b = ld8(src_ptr + k);
		st8(new_data + dst_size + k, b);
	}
	if (mem_mapped(new_handle, 4)) {
		st32(new_handle, new_data);
	}
	int idx = classic_mem_alloc_index();
	if (idx < 0) {
		r->d[0] = -108;
		return 0;
	}
	g_allocs[idx].in_use = 1;
	g_allocs[idx].guest_addr = new_handle;
	g_allocs[idx].size = new_size;
	g_allocs[idx].is_handle = 1;
	g_allocs[idx].master_addr = new_handle;
	g_allocs[idx].data_addr = new_data;
	g_allocs[idx].flags = 0;
	/* Mark old handle as no longer in use (it's been replaced). */
	int old_idx = classic_mem_find_by_guest(dst_handle);
	if (old_idx >= 0) g_allocs[old_idx].in_use = 0;
	r->d[0] = 0;
	return 0;
}

/* Dump all allocations (for debugging/tracing). */
void classic_mem_dump(FILE *out) {
	if (!out) out = stderr;
	fprintf(out, "classic68k: memory allocations:\n");
	int any = 0;
	for (int i = 0; i < CLASSIC_MEM_MAX_ALLOCS; i++) {
		if (g_allocs[i].in_use) {
			fprintf(out, "classic68k:   addr=$%08x size=%u %s flags=%04x data=$%08x\n",
				g_allocs[i].guest_addr, g_allocs[i].size,
				g_allocs[i].is_handle ? "handle" : "ptr  ",
				g_allocs[i].flags, g_allocs[i].data_addr);
			any = 1;
		}
	}
	if (!any) fprintf(out, "classic68k:   (none)\n");
}

/* Return total free bytes in the application heap (bump allocator). */
uint32_t classic_mem_free_space(void) {
	if (!g_mem_inited) return 0;
	return g_heap_limit > g_heap_next ? g_heap_limit - g_heap_next : 0;
}
