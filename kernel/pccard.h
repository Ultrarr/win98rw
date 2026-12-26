/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC Card (PCMCIA) sockets, docs/cleanroom/pccard.md: what the socket code
 * (pccard.c) offers the drivers of cards, and what it asks of them. It
 * knows the socket, the card's own description and its ports and
 * interrupt; what the card does is its driver's. */
#ifndef PCCARD_H
#define PCCARD_H
#include "types.h"

#define PCCARD_SOCKETS 2

struct pccard {                     /* a card that is powered and configured */
    u8 socket;
    u8 func;                        /* its function (tuple FUNCID): 4 a fixed disk */
    u8 irq;                         /* 0: none yet, or none free */
    u16 io;                         /* its first port */
};

struct pccard_driver {
    u8 func;                        /* the cards it takes */
    u8 lines;                       /* the configuration it wants: 1 << lines ports anywhere, */
    u8 index;                       /* and its number on a card that does not describe one */
    /* The card can be used: 0 taken, 1 ask again soon (it is starting), -1
     * not for this driver. A card it has comes through here again after the
     * machine slept: 2 if it is not the one it was. */
    int (*attach)(const struct pccard *c);
    void (*irq)(const struct pccard *c);        /* c->irq is its line from here on */
    void (*out)(u32 socket);        /* the card is out: at once, from the timer interrupt */
    int (*detach)(u32 socket);      /* let go of it: 0, or 1 not now, ask again */
    void (*quiet)(u32 socket);      /* the machine sleeps: end what goes */
};
extern const struct pccard_driver ata_card_driver;     /* ata.c */

void pccard_init(void);             /* finds the sockets, and sets up the cards that are in */
void pccard_tick(void);             /* the timer interrupt */
int pccard_out(u32 socket);         /* no card in it now, or another one */
void pccard_sleep(void);            /* the machine is about to be suspended, */
void pccard_wake(void);             /* and runs again */
void pccard_off(void);              /* a restart: the sockets as the BIOS expects them */
/* for configmg: 1 and the ports (n from *io) and the IRQ (0 none) of the
 * card in socket i, or of the controller (i = PCCARD_SOCKETS) */
int pccard_has(u32 i, u32 *io, u32 *n, u32 *irq);
#endif
