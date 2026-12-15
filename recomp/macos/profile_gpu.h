/* Included by gs_hw.c in diagnostic Mac builds only. Each thread owns three
 * recordings. Retrieve query results and optional pixel checksums only after
 * the ordinary fence has signalled. Never force the game to wait for a probe. */
#include "profile.h"
static TL VkQueryPool mp_pool;
static TL double mp_period;
static TL uint64_t mp_mask;
static TL struct {
    unsigned field;
    uint64_t picture;
    uint32_t width, height;
} mp_slot[3];
static TL VkBuffer mp_buf;
static TL VkDeviceMemory mp_memory;
static TL uint8_t *mp_map;
static TL size_t mp_stride;
static TL uint64_t mp_picture;
static void mp_start_gpu(void) {
    if (!getenv("ROR_MAC_PROFILE") || !getenv("ROR_MAC_GPU")) return;
    VkPhysicalDeviceProperties props;
    VkQueueFamilyProperties families[16];
    uint32_t n = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, families);
    uint32_t bits = families[qfam].timestampValidBits;
    if (!bits) return;
    vkGetPhysicalDeviceProperties(phys, &props);
    mp_mask = UINT64_MAX >> (64 - bits);
    mp_period = props.limits.timestampPeriod;
    VkQueryPoolCreateInfo qc = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0,
                                 VK_QUERY_TYPE_TIMESTAMP, 6, 0 };
    if (vkCreateQueryPool(dev, &qc, NULL, &mp_pool) != VK_SUCCESS) mp_pool = VK_NULL_HANDLE;
    fprintf(stderr, "[profile] role %s queues %d, timer %d bits, %.6f ns/tick, enabled %d\n",
            is_game ? "game" : "presenter", nqueues, bits, mp_period, !!mp_pool);
}

static void mp_begin_gpu(void) {
    unsigned i = rec_serial % 3;
    mp_slot[i].field = mp_field();
    mp_slot[i].picture = 0;
    if (!mp_pool || !mp_slot[i].field) return;
    vkCmdResetQueryPool(cb, mp_pool, 2 * i, 2);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, mp_pool, 2 * i);
}

static void mp_end_gpu(void) {
    unsigned i = rec_serial % 3;
    if (mp_pool && mp_slot[i].field)
        vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, mp_pool, 2 * i + 1);
}

static void mp_done_gpu(uint64_t serial) {
    unsigned i = serial % 3;
    if (mp_slot[i].field && mp_pool) {
        uint64_t times[2] = {0};
        VkResult res = vkGetQueryPoolResults(dev, mp_pool, i * 2, 2, sizeof(times), times,
                                             sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
        uint64_t dt = (times[1] - times[0]) & mp_mask;
        int valid = res == VK_SUCCESS && dt && dt < (mp_mask >> 1);
        mp_event("gpu", is_game, mp_slot[i].field, valid ? (uint64_t)(dt * mp_period) : 0, serial);
    }
    if (mp_slot[i].picture) {
        unsigned w = mp_slot[i].width, h = mp_slot[i].height;
        uint64_t crc = mp_hash(mp_map + i * mp_stride, (size_t)w * h * 4);
        mp_event("pixels", mp_slot[i].picture, crc, w, h);
    }
}
