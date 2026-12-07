# Code on its way into Zephyr

This directory holds code that WallaBMC needs and that is not in a Zephyr
release yet. It is laid out like the Zephyr tree. Zephyr loads it as a
module, through `zephyr/module.yml` at the top of this repository. The
Zephyr tree of the workspace is not changed.

The code is from the `onie-tlvinfo-nvmem` Zephyr branch, at `cad585f046d1`.

| Files | Compared with the branch |
|---|---|
| `include/zephyr/sys/onie_tlvinfo.h`, `lib/utils/onie_tlvinfo.c` | Unmodified |

`CMakeLists.txt`, `Kconfig` and this file are written for WallaBMC.

## Updating

Take the files again from the Zephyr branch, and change the commit above.

## Removing

When WallaBMC moves to a Zephyr release that has all of this, delete this
directory and `zephyr/module.yml`. Nothing else in WallaBMC refers to this
directory.
