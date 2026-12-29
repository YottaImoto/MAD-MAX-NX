#include "../gpu/pm4/pm4.h"
#include "measure.h"

static void submit(u32 count, u32 *const *lists, const u32 *sizes, u32 *const *constants, const u32 *constant_sizes) {
    for (u32 k = 0; k < count; ++k)
        gpu_submit_graphics(lists[k], sizes[k] / 4, constants ? constants[k] : NULL, constants && constant_sizes ? constant_sizes[k] / 4 : 0);
}

i32 IMPORT(sceGnmSubmitCommandBuffers)(u32 count, u32 *const *lists, const u32 *sizes, u32 *const *constants, const u32 *constant_sizes) {
    submit(count, lists, sizes, constants, constant_sizes);
    return 0;
}
i32 IMPORT(sceGnmSubmitCommandBuffersForWorkload)(u64 workload, u32 count, u32 *const *lists, const u32 *sizes, u32 *const *constants,
                                                  const u32 *constant_sizes) {
    submit(count, lists, sizes, constants, constant_sizes);
    return 0;
}
i32 IMPORT(sceGnmSubmitAndFlipCommandBuffers)(u32 count, u32 *const *lists, const u32 *sizes, u32 *const *constants, const u32 *constant_sizes, i32 handle,
                                              u64 rsp) {
    submit(count, lists, sizes, constants, constant_sizes);
    gpu_submit_flip(*(i32 *)(rsp + 8), *(i64 *)(rsp + 24));
    measure_turn();
    return 0;
}
i32 IMPORT(sceGnmSubmitAndFlipCommandBuffersForWorkload)(u64 workload, u32 count, u32 *const *lists, const u32 *sizes, u32 *const *constants,
                                                         const u32 *constant_sizes, u64 rsp) {
    submit(count, lists, sizes, constants, constant_sizes);
    gpu_submit_flip(*(i32 *)(rsp + 16), *(i64 *)(rsp + 32));
    measure_turn();
    return 0;
}
i32 IMPORT(sceGnmSubmitDone)(void) { return 0; }
i32 IMPORT(sceGnmAreSubmitsAllowed)(void) { return 1; }
u32 IMPORT(sceGnmMapComputeQueue)(u32 pipe, u32 queue, u64 ring, u32 words, u32 *read_pointer) { return gpu_map_compute(pipe, ring, words, read_pointer); }
u32 IMPORT(sceGnmMapComputeQueueWithPriority)(u32 pipe, u32 queue, u64 ring, u32 words, u32 *read_pointer, u32 priority) {
    return gpu_map_compute(pipe, ring, words, read_pointer);
}
i32 IMPORT(sceGnmUnmapComputeQueue)(u32 queue) { return gpu_unmap_compute(queue), 0; }
void IMPORT(sceGnmDingDong)(u32 queue, u32 offset) { gpu_ring(queue, offset); }
void IMPORT(sceGnmDingDongForWorkload)(u32 queue, u32 offset, u64 workload) { gpu_ring(queue, offset); }
i32 IMPORT(sceGnmLogicalCuMaskToPhysicalCuMask)(i64 engine, i32 mask) { return mask; }
u64 IMPORT(sceGnmGetTheTessellationFactorRingBufferBaseAddress)(void) {
    static u8 ring[0x20000] __attribute__((aligned(0x10000)));
    return (u64)ring;
}
u32 IMPORT(sceGnmGetOffChipTessellationBufferSize)(void) { return 0x800000; }
i32 IMPORT(sceGnmCreateWorkloadStream)(u64 kind, u32 *out) { return *out = 1, 0; }
i32 IMPORT(sceGnmBeginWorkload)(u32 stream, u64 *out) { return *out = 1, 0; }
