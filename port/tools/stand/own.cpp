#include <malloc/malloc.h>
#include <new>

static void own_free(void *at) {
    if (at) malloc_zone_free(malloc_zone_from_ptr(at), at);
}

void *operator new(size_t size) { return malloc_zone_malloc(malloc_default_zone(), size); }
void *operator new(size_t size, std::align_val_t align) { return malloc_zone_memalign(malloc_default_zone(), (size_t)align, size); }
void operator delete(void *at) noexcept { own_free(at); }
void operator delete(void *at, size_t) noexcept { own_free(at); }
void operator delete(void *at, std::align_val_t) noexcept { own_free(at); }
void operator delete(void *at, size_t, std::align_val_t) noexcept { own_free(at); }
