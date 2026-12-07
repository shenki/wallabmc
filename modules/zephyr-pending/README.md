# Code on its way into Zephyr

This directory holds code that WallaBMC needs and that is not in a Zephyr
release yet. It is laid out like the Zephyr tree. Zephyr loads it as a
module, through `zephyr/module.yml` at the top of this repository. The
Zephyr tree of the workspace is not changed.

The code is from the `onie-tlvinfo-nvmem` Zephyr branch, at `cad585f046d1`.

| Files | Compared with the branch |
|---|---|
| `include/zephyr/sys/onie_tlvinfo.h`, `lib/utils/onie_tlvinfo.c` | Unmodified |
| `include/zephyr/drivers/nvmem_provider/onie_tlvinfo.h` | Comments only |
| `drivers/nvmem_provider/nvmem_provider_onie_tlvinfo.c`, `include/zephyr/dt-bindings/nvmem/onie-tlvinfo.h`, `dts/bindings/nvmem/zephyr,nvmem-onie-tlvinfo.yaml`, `Kconfig` | Changed, see below |

`CMakeLists.txt` and this file are written for WallaBMC.

## What is changed

On the branch the driver uses the NVMEM provider API of Zephyr pull request
[#117593](https://github.com/zephyrproject-rtos/zephyr/pull/117593). That
API needs a change to the NVMEM subsystem, which a module cannot make.

Here the driver has the EEPROM API instead, which the NVMEM subsystem of
Zephyr 4.5 already reads cells from. The subsystem gives an EEPROM one
number, the address of the cell plus the offset into it, so the address of
a cell leaves its low 8 bits free for that offset:

| | Branch | Here |
|---|---|---|
| Address of a cell | type code | type code << 8 |
| `ONIE_TLVINFO_CELL_MAC(index)` | `0x24 \| index << 8` | `0x2400 \| index << 16` |
| Largest cell | no limit | 256 bytes |

Devicetree that uses the macros of `onie-tlvinfo.h` is the same for both.
Only the unit address in a node name differs.

## Updating

Take the unmodified files again from the Zephyr branch, and change the
commit above. Apply a change to the driver by hand.

## Removing

When WallaBMC moves to a Zephyr release that has all of this, delete this
directory and `zephyr/module.yml`, and correct the unit addresses of the
cells. Nothing else in WallaBMC refers to this directory.
