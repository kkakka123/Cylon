# Cylon Project

## Overview
CXL-SSD emulation research project based on FEMU (QEMU-based NVMe SSD emulator).
CylonFEMU is the modified FEMU with CXL-SSD support (femu_mode=6).

## Build
```bash
# 1. Copy scripts from source
cd CylonFEMU/femu-scripts
bash femu-copy-scripts.sh   # copies scripts to build-femu/

# 2. Compile in build-femu
cd CylonFEMU/build-femu
bash femu-compile.sh        # uses gcc-11, AVX2, KVM
```

## Run
```bash
cd CylonFEMU/build-femu
sudo bash run-cxlssd.sh [ssd_size_MB]

# Common sizes:
#   16384  = 16GB
#   49152  = 48GB
#   98304  = 96GB
```

Requires: `~/images/ubuntu22.qcow2` VM disk image.

## Key Files
- `CylonFEMU/hw/femu/bbssd/ftl.c` — FTL (Flash Translation Layer) implementation
- `CylonFEMU/build-femu/run-cxlssd.sh` — VM launch script (CXL-SSD mode)
- `CylonFEMU/femu-scripts/` — source scripts (copy to build-femu before use)

## CXL-SSD Parameters (run-cxlssd.sh)
- Backend: `/dev/mem` at offset `0x480000000`
- Buffer: `ssd_size / 10` MB, replacement policy configurable (1:LIFO 2:FIFO 3:S3FIFO 4:CLOCK)
- VM: 8 vCPUs, 8GB DRAM, SSH forwarded to port 8080
