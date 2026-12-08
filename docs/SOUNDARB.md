# The sound card between DOS programs and Windows programs

One sound card, several users: Windows programs through WINMM and DSOUND,
and DOS programs in any number of DOS VMs that program the card's ports
themselves. Without a rule a DOS game in a window and Winamp would write
to the same chip at once (noise or a hung card). Windows 98 either
virtualises the card (its sound VxD) or asks the user about the
contention. win98rw gives the card to one user at a time
(`kernel/sndarb.c`; our design).

## The rule

- **The card's ports.** The Sound Blaster that `BLASTER` names when the
  kernel starts (its 16 ports, the MPU-401 from `P`, the OPL at 388h), and
  whatever WINMM's driver finds (a Sound Blaster, ESS or WSS codec, the
  OPL: vendor API 418h). They are trapped in every VM.
- **A DOS VM** that touches one of them while nobody has the card takes
  it: from then on the ports are not trapped while that VM runs, so its
  program drives the card at full speed. It gives the card back when the
  program that took it ends (INT 21h AH=4Ch or INT 20h), when its DPMI
  client ends, or when the VM ends. The card's IRQ follows the VM that
  unmasks it (`kernel/vpicd.c`) and DOS VMs' ISA DMA is virtual
  (`kernel/vdmad.c`), as before.
- **Everyone else** does not see the card: another DOS VM reads FFh from
  its ports and its writes go nowhere, so its program finds no Sound
  Blaster (as with nothing in the slot), and WINMM's `waveOutOpen`,
  `waveInOpen` and the FM synthesizer's `midiOutOpen` answer
  `MMSYSERR_ALLOCATED` (as for a card in use).
- **WINMM** has the card while it plays, records or has the FM
  synthesizer open (vendor 419h/41Ah, counted), and while it probes the
  chip the first time. A DOS program that touches the card meanwhile
  does not see it.

The kernel log says who takes and gives back the card
(`sndarb: VM 2 takes the sound card`) and, once per VM, who was refused.

A port a VxD handles stays the VxD's: a Windows 98 sound VxD loaded by
the native backend (`SB16.VXD` and the like) arbitrates its card itself,
and when it installs its handlers the arbiter lets those ports go.
The AC'97, HD Audio and WDM backends are not arbitrated: DOS programs
cannot drive those chips anyway, except through a chip's own Sound
Blaster emulation, which then has a `BLASTER` of its own.

`W98RW_SNDARB=OFF` (the win98rw settings page, "Sound card for one DOS
program at a time") turns the arbiter off: the ports are not trapped and
everyone writes to the card, as before.

## Vendor API

INT 2Fh AX=168Ah "W98RW" (`kernel/dpmi.c`), from WINMM:

| EAX | In | Out |
|---|---|---|
| 418h | EBX = first port, ECX = ports (1-64) | the card's ports, trapped from now on |
| 419h | | WINMM takes the card: EAX = 0, or 170 (busy) and EBX = the VM that has it; each 419h wants its 41Ah |
| 41Ah | | WINMM gives it back |
| 41Bh | | EBX = who has it: 0 nobody, FFFFh WINMM, else the VM's id; ECX = WINMM's count |

## Tests

`ARBTEST.COM` (`tests/arbtest.asm`, main run, after `SBTEST`): a second
VM resets the DSP and so takes the card; this VM must then read FFh
instead of the reset's AAh; when the second VM ends, the card is free and
the reset works here. `SNDTEST` checks that the kernel sees WINMM holding
the card while a wave device is open and nobody after it closes.
