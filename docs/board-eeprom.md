# Board EEPROM

Some boards have an EEPROM that holds their identity: a serial number, a
product name, and the MAC addresses of the board. WallaBMC reads it at boot.

## Format

The EEPROM holds an
[ONIE TlvInfo](https://opencomputeproject.github.io/onie/design-spec/hw_requirements.html#board-eeprom-information-format)
structure at offset 0. This is the format the U-Boot `tlv_eeprom` command and
the Linux `onie,tlv-layout` nvmem layout read.

A second copy can follow, at `CONFIG_APP_VPD_EEPROM_BACKUP_OFFSET` (default
0x800). It is used when the first copy is missing or fails its CRC.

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

The EEPROM gives a base address and a count. The BMC takes the address at
`CONFIG_APP_VPD_EEPROM_BMC_MAC_INDEX` from the base. The default is 2: the
Atlantis boards give the first two addresses to the Ethernet ports of the
SoC, and the third to the BMC.

If the count is not greater than the index, or there is no valid data, the
BMC keeps the address its Ethernet driver chose. On STM32 that address is
made from the unique ID of the MCU.

The address is set once, at boot, before DHCP starts.

## Shell

`vpd show` lists every entry and the MAC addresses:

```
uart:~$ vpd show
...
Board product name: Atlantis EVB
Board serial number: ATL0042
Board manufacture date: 12/07/2026 10:00:00
Board platform name: riscv64-tenstorrent-atlantis-evb-r0
Board vendor: Tenstorrent
Board ID: 0x0002, PCB revision 1, BOM revision 1, variant 0
Board MAC address 0: 20:8c:47:00:01:7e
Board MAC address 1: 20:8c:47:00:01:7f
Board MAC address 2: 20:8c:47:00:01:80 (BMC)
```

`vpd read` reads the EEPROM again, for use after it has been programmed. A
new MAC address is applied at the next boot.

## Adding it to a board

Point the `wallabmc,vpd-eeprom` chosen node at the EEPROM. That turns on
`CONFIG_APP_VPD_EEPROM`:

```dts
/ {
	chosen {
		wallabmc,vpd-eeprom = &eeprom0;
	};
};
```

The Atlantis SLT and EVB boards do this in
`boards/tenstorrent/common/atlantis_wallabmc.dtsi`.

## Decoder

The decoder is in `lib/onie_tlvinfo`. It works on a buffer and does no I/O,
and has no dependency on the rest of WallaBMC. Its tests run on the host:

```
west build -p always -b native_sim/native/64 wallabmc/tests/lib/onie_tlvinfo -t run
```
