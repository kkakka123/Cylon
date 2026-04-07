#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/syscall.h>

/* mbind constants - avoid dependency on libnuma */
#define MPOL_BIND       2
#define MPOL_MF_STRICT  (1 << 0)
#define MPOL_MF_MOVE    (1 << 1)

static long sys_mbind(void *addr, unsigned long len, int mode,
                      const unsigned long *nodemask, unsigned long maxnode,
                      unsigned flags)
{
    return syscall(__NR_mbind, addr, len, mode, nodemask, maxnode, flags);
}

#define PAGE_SIZE 4096

static inline uint64_t get_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

typedef struct {
    uint64_t total_ns;
    uint64_t min_ns;
    uint64_t max_ns;
    int count;
} latency_stat;

static void stat_init(latency_stat *s) {
    s->total_ns = 0;
    s->min_ns = UINT64_MAX;
    s->max_ns = 0;
    s->count = 0;
}

static void stat_record(latency_stat *s, uint64_t lat) {
    s->total_ns += lat;
    if (lat < s->min_ns) s->min_ns = lat;
    if (lat > s->max_ns) s->max_ns = lat;
    s->count++;
}

static void stat_print(const char *label, latency_stat *s) {
    printf("\n=== %s ===\n", label);
    printf("Pages accessed: %d\n", s->count);
    if (s->count > 0) {
        printf("Avg latency:    %lu ns\n", s->total_ns / s->count);
        printf("Min latency:    %lu ns\n", s->min_ns);
        printf("Max latency:    %lu ns\n", s->max_ns);
    }
}

int main(int argc, char *argv[]) {
    if (argc < 3) {
        printf("Usage: %s <fill_MB> <access_MB> [mode] [dax_device|numa_node]\n", argv[0]);
        printf("  fill_MB:    size to fill DRAM buffer (should >= buffer size)\n");
        printf("  access_MB:  size of new region to access (forces misses)\n");
        printf("  mode:       'devdax' or 'sysram' (default: sysram)\n");
        printf("  For devdax:  4th arg = dax device path (default: /dev/dax0.0)\n");
        printf("  For sysram:  4th arg = NUMA node id (default: 1)\n");
        printf("  Example: %s 1700 200 sysram 1\n", argv[0]);
        printf("  Example: %s 1700 200 devdax /dev/dax0.0\n", argv[0]);
        return 1;
    }

    size_t fill_mb = atol(argv[1]);
    size_t access_mb = atol(argv[2]);
    const char *mode = (argc >= 4) ? argv[3] : "sysram";
    int use_devdax = (strcmp(mode, "devdax") == 0);

    size_t fill_size = fill_mb * 1024ULL * 1024;
    size_t access_size = access_mb * 1024ULL * 1024;
    size_t total_size = fill_size + access_size;
    size_t fill_pages = fill_size / PAGE_SIZE;
    size_t access_pages = access_size / PAGE_SIZE;

    char *buf = NULL;
    int fd = -1;

    if (use_devdax) {
        const char *dax_dev = (argc >= 5) ? argv[4] : "/dev/dax0.0";
        printf("=== CXL-SSD Cache Benchmark (devdax mode) ===\n");
        printf("Device: %s\n", dax_dev);

        fd = open(dax_dev, O_RDWR);
        if (fd < 0) {
            perror("open dax device failed");
            return 1;
        }
        buf = (char *)mmap(NULL, total_size, PROT_READ | PROT_WRITE,
                           MAP_SHARED, fd, 0);
        if (buf == MAP_FAILED) {
            perror("mmap failed");
            close(fd);
            return 1;
        }
    } else {
        int node = (argc >= 5) ? atoi(argv[4]) : 1;
        printf("=== CXL-SSD Cache Benchmark (system-ram mode) ===\n");
        printf("NUMA node: %d\n", node);

        buf = (char *)mmap(NULL, total_size, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (buf == MAP_FAILED) {
            perror("mmap anonymous failed");
            return 1;
        }

        unsigned long nodemask = 1UL << node;
        if (sys_mbind(buf, total_size, MPOL_BIND, &nodemask,
                      sizeof(nodemask) * 8, MPOL_MF_MOVE | MPOL_MF_STRICT) != 0) {
            perror("mbind failed");
            munmap(buf, total_size);
            return 1;
        }
    }

    printf("Fill: %zu MB (%zu pages), Access: %zu MB (%zu pages)\n",
           fill_mb, fill_pages, access_mb, access_pages);
    printf("Buffer size (expected): ~%zu MB\n\n", fill_mb / 20);

    volatile char sink;
    latency_stat stat;

    /* ============================================================
     * Phase 1: Fill buffer (sequential write to warm up cache)
     * ============================================================ */
    printf("[Phase 1] Filling DRAM buffer with WRITE (%zu MB)...\n", fill_mb);
    stat_init(&stat);
    for (size_t i = 0; i < fill_pages; i++) {
        uint64_t start = get_ns();
        buf[i * PAGE_SIZE] = (char)(i & 0xFF);
        uint64_t end = get_ns();
        stat_record(&stat, end - start);

        if (stat.count <= 10 || stat.count % 100000 == 0)
            printf("  page %6d: %lu ns (write cold)\n", stat.count, end - start);
    }
    stat_print("Phase 1: Write Cold Miss (fill)", &stat);

    /* ============================================================
     * Phase 2: Read Hit — re-read pages that should be in cache
     * (last buffer_size worth of pages from Phase 1)
     * ============================================================ */
    size_t buf_pages = fill_pages / 20;  /* approximate buffer size */
    if (buf_pages > fill_pages) buf_pages = fill_pages;
    if (buf_pages > 10000) buf_pages = 10000;
    size_t hit_start = (fill_pages > buf_pages) ? fill_pages - buf_pages : 0;

    printf("\n[Phase 2] Read Hit — re-reading last %zu pages of fill region...\n", buf_pages);
    stat_init(&stat);
    for (size_t i = hit_start; i < hit_start + buf_pages; i++) {
        uint64_t start = get_ns();
        sink = buf[i * PAGE_SIZE];
        uint64_t end = get_ns();
        stat_record(&stat, end - start);

        if (stat.count <= 10)
            printf("  page %6d: %lu ns (read hit)\n", stat.count, end - start);
    }
    stat_print("Phase 2: Read Hit", &stat);

    /* ============================================================
     * Phase 3: Write Hit — write to pages already in cache
     * ============================================================ */
    printf("\n[Phase 3] Write Hit — writing to last %zu pages of fill region...\n", buf_pages);
    stat_init(&stat);
    for (size_t i = hit_start; i < hit_start + buf_pages; i++) {
        uint64_t start = get_ns();
        buf[i * PAGE_SIZE] = (char)((i + 1) & 0xFF);
        uint64_t end = get_ns();
        stat_record(&stat, end - start);

        if (stat.count <= 10)
            printf("  page %6d: %lu ns (write hit)\n", stat.count, end - start);
    }
    stat_print("Phase 3: Write Hit", &stat);

    /* ============================================================
     * Phase 4: Read Miss — access new region beyond fill
     * ============================================================ */
    char *miss_region = buf + fill_size;
    printf("\n[Phase 4] Read Miss — accessing %zu MB of new pages...\n", access_mb);
    stat_init(&stat);
    for (size_t i = 0; i < access_pages; i++) {
        uint64_t start = get_ns();
        sink = miss_region[i * PAGE_SIZE];
        uint64_t end = get_ns();
        stat_record(&stat, end - start);

        if (stat.count <= 20 || stat.count % 10000 == 0)
            printf("  page %6d: %lu ns (read miss)\n", stat.count, end - start);
    }
    stat_print("Phase 4: Read Miss", &stat);

    /* ============================================================
     * Phase 5: Write Miss — write to new pages (re-mmap or use
     * pages beyond access region, but we reuse miss_region after
     * it was read in Phase 4 — so we first evict by re-filling)
     * ============================================================ */
    printf("\n[Phase 5] Re-filling to evict Phase 4 pages...\n");
    for (size_t i = 0; i < fill_pages; i++) {
        sink = buf[i * PAGE_SIZE];
    }
    printf("Done. Now writing to miss region (expect write miss)...\n");

    stat_init(&stat);
    for (size_t i = 0; i < access_pages; i++) {
        uint64_t start = get_ns();
        miss_region[i * PAGE_SIZE] = (char)(i & 0xFF);
        uint64_t end = get_ns();
        stat_record(&stat, end - start);

        if (stat.count <= 20 || stat.count % 10000 == 0)
            printf("  page %6d: %lu ns (write miss)\n", stat.count, end - start);
    }
    stat_print("Phase 5: Write Miss", &stat);

    /* ============================================================
     * Summary
     * ============================================================ */
    printf("\n========================================\n");
    printf("  CXL-SSD Cache Benchmark Summary\n");
    printf("========================================\n");
    printf("  Fill: %zu MB, Access: %zu MB, Mode: %s\n", fill_mb, access_mb, mode);
    printf("========================================\n\n");

    munmap(buf, total_size);
    if (fd >= 0) close(fd);
    return 0;
}
