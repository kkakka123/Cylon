#!/bin/bash
# cxl create-region -m -t ram  -d decoder0.0 -w 1 -g 4096 mem0
#
# # Touch all the pages to trigger cold EPT faults and populate the EPT tables.
# daxctl reconfigure-device --mode=devdax --force dax0.0
# ./femu-cxl-test/cxl_warmup
#
# if [ $1 == "system_ram" ]; then
#     echo "Reconfiguring DAX device to system RAM mode..."
#     # will be appear as a CPU-less NUMA Node in the system.
#     daxctl reconfigure-device --mode=system-ram --force dax0.0
# elif [ $1 == "devdax" ]; then
#     echo "Configured DAX device to devdax mode..."
# else
#     echo "Usage: $0 [system_ram|devdax]"
# fi

# Fixed version
MODE=${1:-}
SSD_SIZE_GB=${2:-16}

if [ -z "$MODE" ]; then
    echo "Usage: $0 [system_ram|devdax] [ssd_size_GB (default: 16)]"
    exit 1
fi

echo "=== 1. CXL region 생성 ==="
cxl create-region -m -t ram -d decoder0.0 -w 1 -g 4096 mem0
sleep 1

echo "=== 2. devdax 모드 + warmup (EPT populate) ==="
daxctl reconfigure-device --mode=devdax --force dax0.0
sleep 1
./cxl_warmup $SSD_SIZE_GB
sleep 1

if [ "$MODE" == "system_ram" ]; then
    echo "=== 3. system-ram 모드 전환 ==="
    daxctl reconfigure-device --mode=system-ram --force dax0.0
elif [ "$MODE" == "devdax" ]; then
    echo "=== 3. devdax 모드 유지 ==="
else
    echo "Unknown mode: $MODE"
    echo "Usage: $0 [system_ram|devdax] [ssd_size_GB]"
    exit 1
fi

echo "=== 완료 ==="
numactl -H 2>/dev/null || true
