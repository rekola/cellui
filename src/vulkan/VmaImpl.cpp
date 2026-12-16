// The allocator's implementation, in a file of its own: it is compiled
// without our warning flags, and its functions come from volk.
#include <volk.h>

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
