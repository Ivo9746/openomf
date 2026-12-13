#include "utils/allocator.h"

#ifdef OMF_COUNT_ALLOCATIONS

// Per thread, so that the audio and network threads do not disturb a measurement.
#ifdef _MSC_VER
static __declspec(thread) size_t allocation_count = 0;
#else
static _Thread_local size_t allocation_count = 0;
#endif

void omf_count_allocation(void) {
    allocation_count++;
}

size_t omf_allocation_count(void) {
    return allocation_count;
}

#else

size_t omf_allocation_count(void) {
    return 0;
}

#endif // OMF_COUNT_ALLOCATIONS
