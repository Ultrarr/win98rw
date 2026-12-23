# ISA Plug and Play: finding the cards and their resources

How the kernel finds Plug and Play cards in ISA slots and gives their
functions to CONFIGMG (`kernel/isapnp.c`). Sources: "Plug and Play ISA
Specification", version 1.0a (Compaq, Intel, Microsoft), and what the
device tree of Windows 98 SE holds, read by a probe through CFGMGR32 and
the registry in 86Box on 23 December 2026 with a Yamaha YMF719, ESS
ES1868, Analog Devices AD1816, Gravis UltraSound PnP and Crystal CS4236B.
`ISAPNP.VXD` was not disassembled.

`W98RW_ISAPNP=OFF` ([SETTINGS.md](../SETTINGS.md)) leaves the cards alone.

## 1. The cards

- Two write ports, 279h (register number) and A79h (its value), and one
  read port that the software chooses between 203h and 3FFh.
- The initiation key, 32 writes of a shift register that begins with 6Ah,
  makes the cards listen. "Wait for key" (02h to register 02h) ends it.
- Isolation: with register 01h selected every card without a number
  answers 72 pairs of reads, one pair for a bit of its serial identifier;
  55h and AAh are a 1. A card that reads another's 1 where it has a 0
  drops out. The one left has a good checksum and gets a number (CSN).
- SE reads through **277h**; the kernel tries that first, then 213h to
  273h and 393h up in steps of 10h, never 280h–38Fh, where a read resets
  some network cards. A port that a node or a BAR has is left out.
- The kernel resets the numbers that the BIOS or a DOS program gave
  (register 02h, bit 2). What the devices were given stays.

## 2. What a device can use

The resource data (register 04h, ready when bit 0 of register 05h is set)
is a list of tags. Those used here:

| Tag | Meaning |
|---|---|
| 01h | version: the specification's (BCD) and the card's own |
| 02h | a logical device begins: its id |
| 03h | a compatible id |
| 04h, 05h | IRQ mask with an optional type byte, DMA mask |
| 06h, 07h | a choice of resources begins (0 good, 1 acceptable, 2 suboptimal), the choices end |
| 08h, 09h | ports: a range with alignment and length, or one place |
| 81h | 24-bit memory |
| 82h | a name |
| 0Fh | the end |

What stands before the first or after the last choice belongs to all of
them. The 32-bit memory tags (85h, 86h) are not read: no card seen has one.

## 3. The nodes, as on SE

- `ISAPNP\READDATAPORT\0` holds the read port, four ports from 274h.
- One node for every logical device: `ISAPNP\<card id>_DEVnnnn\<serial>`,
  the serial number as eight hex digits, for example
  `ISAPNP\YMH0800_DEV0000\80860001`. An off device gets a node as well.
- Hardware key: `HardwareID` = `*<device id>,ISAPNP\<card id>_DEVnnnn`,
  `CompatibleIDs` = `*<id>,...`, `HWRevision` = `1.0.10` (specification,
  card), `UniqueID`, `Capabilities` 14 00 00 00 and the name from the card
  as `DeviceDesc`.
- `CM_Get_Bus_Info`: type 10h (`BusType_ISAPNP`) and the bytes CSN,
  logical device, read port (a word). The AD1816's VxD skips a test of its
  IRQ on this type.
- One basic configuration for every choice, its descriptors in the order
  of the card's list. Priority: good 2000h, acceptable 3000h, suboptimal
  5000h. If the BIOS turned the device on with resources that one choice
  allows, they are the boot configuration.
- The device keeps its boot configuration when it is free, otherwise
  [CONFIGMG chooses](configmg.md#7-nodes-at-work). Before `CONFIG_START`
  the kernel writes the resources into the device in the order of the
  descriptors and turns it on. One that is given nothing, or whose driver
  stops, is turned off.
- A device without a driver key takes that of another card of the same
  kind (another serial number, our choice), so that a disk can move to
  another machine.

`DRVINST /F` finds a pack driver by the ids of the hardware key
([DRIVERPACK.md](../DRIVERPACK.md#the-devices)).

## 4. Check

86Box emulates the cards; QEMU has none, so CI does not run this code.
[Pack drivers in 86Box](../testing/drivers.md#pack-drivers-in-86box) lists
what was run. The kernel log names each card, device and its resources
(`isapnp:`, `configmg: ... has IRQ 5 ...`).
