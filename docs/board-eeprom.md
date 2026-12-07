# Board EEPROM

Some boards have an EEPROM that holds their identity: a serial number, a
product name, and the MAC addresses of the board. WallaBMC reads it at boot.

## Format

The EEPROM holds an
[ONIE TlvInfo](https://opencomputeproject.github.io/onie/design-spec/hw_requirements.html#board-eeprom-information-format)
structure at offset 0. This is the format the U-Boot `tlv_eeprom` command and
the Linux `onie,tlv-layout` nvmem layout read.

A second copy can follow, as a backup. It is used when the first copy is
missing or fails its CRC. The offsets are given in the devicetree.

## What is used

| Entry | Used for |
|---|---|
| Serial number | Redfish `SerialNumber` of the system and the chassis |
| Product name | Redfish `Name` of the system |
| Vendor | Redfish `Manufacturer` of the system and the chassis |
| Base MAC address, number of MAC addresses | The MAC address of the BMC |

Without an entry, or without valid data in the EEPROM, the values built into
the firmware are used (`CONFIG_REDFISH_SYSTEM_*`), and the BMC still boots.
The log has a warning.

## MAC address

The EEPROM gives a base address and a count. The Ethernet driver takes the
address of the BMC from an NVMEM cell, when the driver starts, so the
interface never has another address. The cell says how far above the base
address the BMC is. On the Atlantis boards that is 2: the first two
addresses are for the Ethernet ports of the SoC, and the third is for the
BMC.

If the EEPROM does not count that many addresses, or there is no valid data,
the driver falls back to its default. On STM32 that address is made from the
unique ID of the MCU.

## Shell

`vpd show` lists every entry and the MAC addresses:

```
uart:~$ vpd show
...
Board product name: Atlantis EVB
Board serial number: ATL0042
Board manufacture date: 2026-12-07T10:00:00
Board platform name: riscv64-tenstorrent-atlantis-evb-r0
Board vendor: Tenstorrent
Board ID: 0x0002, PCB revision 1, BOM revision 1, variant 0
Board MAC address 0: 20:8c:47:00:01:7e
Board MAC address 1: 20:8c:47:00:01:7f
Board MAC address 2: 20:8c:47:00:01:80
```

The EEPROM stores the manufacture date as `MM/DD/YYYY HH:MM:SS`, which the
format fixes. It is shown in ISO 8601 order, and has no time zone.

`vpd read` reads the EEPROM again, for use after it has been programmed. A
new MAC address is applied at the next boot.

## Adding it to a board

Describe the EEPROM with a `zephyr,nvmem-onie-tlvinfo` node, give the
Ethernet controller a cell of it, and point the `wallabmc,vpd-tlvinfo`
chosen node at it. That turns on `CONFIG_APP_VPD_EEPROM`:

```dts
#include <zephyr/dt-bindings/nvmem/onie-tlvinfo.h>

/ {
	chosen {
		wallabmc,vpd-tlvinfo = &board_tlvinfo;
	};

	board_tlvinfo: board-tlvinfo {
		compatible = "zephyr,nvmem-onie-tlvinfo";
		eeprom = <&eeprom0>;
		offsets = <0 0x800>;

		nvmem-layout {
			compatible = "fixed-layout";
			#address-cells = <1>;
			#size-cells = <1>;

			bmc_mac: mac-address@22400 {
				reg = <ONIE_TLVINFO_CELL_MAC(2) 6>;
				read-only;
				#nvmem-cell-cells = <0>;
			};
		};
	};
};

&mac {
	nvmem-cells = <&bmc_mac>;
	nvmem-cell-names = "mac-address";
};
```

The Atlantis SLT and EVB boards do this in
`boards/tenstorrent/common/atlantis_wallabmc.dtsi`.

The EEPROM and the `zephyr,nvmem-onie-tlvinfo` device have to start before
the Ethernet driver. `Kconfig` sets their init priorities for that, and the
build fails if the order is wrong.

## Where the code is

The decoder and the `zephyr,nvmem-onie-tlvinfo` driver are written for
Zephyr and are not in a release yet. Until they are, WallaBMC carries a copy, see
[modules/zephyr-pending](../modules/zephyr-pending/README.md). Zephyr itself
is not changed.

The tests of the decoder run on the host:

```
west build -p always -b native_sim/native/64 wallabmc/tests/lib/onie_tlvinfo -t run
```
