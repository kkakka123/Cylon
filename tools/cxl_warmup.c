// #include <sys/ioctl.h>                                                                                                                              [21/237]
// #include <stdint.h>
// #include <time.h>
//
// #define MMAP_SIZE ((uint64_t)96*1024*1024*1024)
//
// #include <omp.h>
// int main(int argc, char** argv){
//
//     uint64_t sz = MMAP_SIZE;
//     if (argc==2)
//         sz = (uint64_t)atoi(argv[1])*1024*1024*1024;
//     }
//
//     uint64_t *cxl = (uint64_t*)mmap(NULL, sz, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
//     ...
// }

/* Fixed version */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <omp.h>

#define MMAP_SIZE ((uint64_t)96*1024*1024*1024)
#define DAX_DEV "/dev/dax0.0"

int main(int argc, char** argv){

    uint64_t sz = MMAP_SIZE;
    if (argc >= 2)
        sz = (uint64_t)atoi(argv[1])*1024*1024*1024;

    const char *dev = (argc >= 3) ? argv[2] : DAX_DEV;

    int fd = open(dev, O_RDWR);
    if (fd < 0) {
        perror("open dax device");
        exit(1);
    }

    uint64_t *cxl = (uint64_t*)mmap(NULL, sz, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
    if (cxl == MAP_FAILED) {
        perror("mmap");
        close(fd);
        exit(1);
    }

    printf("CXL warmup: %.1f GB (%s)\n", sz/1024./1024./1024., dev);

    #pragma omp parallel for num_threads(8)
    for (uint64_t i = 0; i < sz/8; i += 4096/8) {
        cxl[i] = 0;
    }

    munmap(cxl, sz);
    close(fd);
    printf("Done\n");
    return 0;
}
