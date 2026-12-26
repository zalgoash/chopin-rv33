# chopin-rv33

Run bare-metal dual-core `RV32IMAFC` code on the MediaTek MT6891 (`chopin`) SCP coprocessor directly from Linux, with zero flash writes.

[![License: GPL v3](https://img.shields.io/badge/License-GPL_3.0-0060DF?style=flat&logo=gnu&logoColor=white&labelColor=202124)](https://www.gnu.org/licenses/gpl-3.0)

Stock `scp_a`/`scp_b` partitions stay untouched. A `halt` + `scp_reset` restores stock FreeRTOS in ~3s without rebooting.

## Tested Hardware & Addresses

- Device: Poco X3 GT (`chopin`, MT6891, MIUI 14 `V14.0.6.0.TKPMIXM`, kernel `4.14.357-openela`)
- Core: Dual-core `RV32IMAFC` (`misa=0x40901125` -> `RV32ACFIMUX`)
- `SCP_TCM`: `0x10500000` (`1.5 MB`)
- `CORE0` / `CORE1` regs: `0x10730000` / `0x10740000`
- Shared mailbox: `0x10500100`, RPC buffer: `0x10500200` (`3584` B)

## Files

- `rv33ctl.c`: kernel module exposing `/dev/rv33_tcm` and `/sys/kernel/rv33/{status,cmd}`
- `sdk/`: freestanding `RV32IMAFC` runtime (`link.ld`, `crt0.S`, `main.c`)
- `rv33.py`: CLI over `adb` from host or direct local I/O on device as root (auto-detected, override via `RV33_MODE=local|adb`)

## Build

```sh
make -C <KERNEL_SRC> O=<KERNEL_OUT> M="$PWD" ARCH=arm64 CC=clang LD=ld.lld modules

riscv64-unknown-elf-gcc -march=rv32imafc_zicsr -mabi=ilp32f -O2 -ffreestanding -nostdlib -fno-builtin \
  -Wl,-T,sdk/link.ld -Wl,--build-id=none sdk/crt0.S sdk/main.c -o rv33_worker.elf
riscv64-unknown-elf-objcopy -O binary rv33_worker.elf rv33_worker.bin
```

## Run

```sh
adb root
adb push rv33ctl.ko /data/local/tmp/
adb shell 'insmod /data/local/tmp/rv33ctl.ko && rm -f /data/local/tmp/rv33ctl.ko'

./rv33.py run rv33_worker.bin --smp
./rv33.py crc32 "chopin dual-core RV32IMAFC test"
./rv33.py fpu 1000
./rv33.py info
./rv33.py restore
```

## Observed Results

- Dual-core execution verified (`hart0Cnt=1747378`, `hart1Cnt=3495790`)
- IEEE CRC-32 RPC verified (`0x4d1c0a62 == zlib.crc32`)
- Hardware FPU verified (`1000` iters -> `0x447b4014`, `1005.001221`)
- Runtime restore verified (`SCP A is ready`)

## Notes & Limits

- Needs `CONFIG_MODULES=y` (no enforced `CONFIG_MODULE_SIG`) and root (`adb root` for host mode, or root on device for local mode).
- Concurrent `amoadd.w` from both harts on uncached `SCP_TCM` traps to `0x4` (`0x108c -> 0x4`).
- `wdt_reset` blocks inside `scp_aed()`; `restore` wakes/halts SCP first and uses `666 1 1` on `/sys/class/misc/scp/scp_reset`.