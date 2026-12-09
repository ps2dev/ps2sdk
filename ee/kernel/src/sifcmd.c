/*
# _____     ___ ____     ___ ____
#  ____|   |    ____|   |        | |____|
# |     ___|   |____ ___|    ____| |    \    PS2DEV Open Source Project.
#-----------------------------------------------------------------------
# (C)2001, Gustavo Scotti (gustavo@scotti.com)
# (c) 2003 Marcus R. Brown (mrbrown@0xd6.org)
# Licenced under Academic Free License version 2.0
# Review ps2sdk README & LICENSE files for further details.
*/

/**
 * @file
 * EE SIF commands
 * MRB: This file now contains the SIF routines included
 * with libpsware.  Bug reports welcome.
 */

#include <tamtypes.h>
#include <kernel.h>
#include <sifcmd.h>
#include <iopcontrol.h>

#define CMD_PACKET_MAX      128
#define CMD_PACKET_DATA_MAX 112
#define SYS_CMD_HANDLER_MAX 32

/* EE DMAC registers.  */
#define DMAC_COMM_STAT 0x1000e010
#define DMAC_SIF0_CHCR 0x1000c000
#define CHCR_STR       0x100
#define STAT_SIF0      0x20

/** Even though I'm reluctant to do this, I've made this structure binary
   compatible with the SCE libs and ps2lib.  In all implementations, a pointer
   to this data is stored in SIF register 0x80000001.  Each routine that
   relies on this data can then use the data referenced from that register, so
   that even if a SIF library is initialized after this one, we should still
   work exactly as expected.  */
struct cmd_data
{
    /** Command packet received from the IOP */
    void *pktbuf;
    void *unused;
    /** Address of IOP SIF DMA receive address */
    void *iopbuf;
    SifCmdSysHandlerData_t *sys_cmd_handlers;
    u32 nr_sys_handlers;
    SifCmdHandlerData_t *usr_cmd_handlers;
    u32 nr_usr_handlers;
    int *sregs;
} __attribute__((aligned(64)));

extern struct cmd_data _sif_cmd_data;
extern unsigned int _SifSendCmd(int cid, int mode, void *pkt, int pktsize, void *src,
                                void *dest, int size);
extern int _SifCmdIntHandler(int channel);

#ifdef F__SifSendCmd
unsigned int _SifSendCmd(int cid, int mode, void *pkt, int pktsize, void *src,
                                void *dest, int size)
{
    SifDmaTransfer_t dmat[2];
    SifCmdHeader_t *header;
    int count = 0;

    pktsize &= 0xff;

    if (pktsize > CMD_PACKET_DATA_MAX)
        return 0;

    header        = (SifCmdHeader_t *)pkt;
    header->cid   = cid;
    header->psize = pktsize;
    header->dest  = NULL;

    if (size > 0) {
        header->dsize = size;
        header->dest  = dest;

        if (mode & SIF_CMD_M_WBDC) /* if mode is & 4, flush reference cache */
            sceSifWriteBackDCache(src, size);

        dmat[count].src  = src;
        dmat[count].dest = dest;
        dmat[count].size = size;
        dmat[count].attr = 0;
        count++;
    }

    dmat[count].src  = pkt;
    dmat[count].dest = _sif_cmd_data.iopbuf;
    dmat[count].size = pktsize;
    dmat[count].attr = SIF_DMA_ERT | SIF_DMA_INT_O;
    count++;

    sceSifWriteBackDCache(pkt, pktsize);

    if (mode & SIF_CMD_M_INTR) /* INTERRUPT DMA TRANSFER */
        return isceSifSetDma(dmat, count);
    else
        return sceSifSetDma(dmat, count);
}
#endif

#ifdef F_sceSifSendCmd
unsigned int sceSifSendCmd(int cid, void *packet, int packet_size, void *src_extra,
    void *dest_extra, int size_extra)
{
    return _SifSendCmd(cid, 0, packet, packet_size,
                       src_extra, dest_extra, size_extra);
}
#endif

#ifdef F_isceSifSendCmd
unsigned int isceSifSendCmd(int cid, void *packet, int packet_size, void *src_extra,
    void *dest_extra, int size_extra)
{
    return _SifSendCmd(cid, SIF_CMD_M_INTR, packet, packet_size,
                       src_extra, dest_extra, size_extra);
}
#endif

#ifdef F__SifCmdIntHandler
int _SifCmdIntHandler(int channel)
{
    u128 packet[8];
    u128 *pktbuf;
    struct cmd_data *cmd_data = &_sif_cmd_data;
    SifCmdHeader_t *header;
    int size, pktquads, id, i = 0;

    (void)channel;

    EI();

    header = (SifCmdHeader_t *)cmd_data->pktbuf;

    if (!(size = header->psize))
        goto out;

    pktquads      = (size + 30) >> 4;
    header->psize = 0;
    if (pktquads) {
        pktbuf = (u128 *)cmd_data->pktbuf;
        while (pktquads--) {
            packet[i] = pktbuf[i];
            i++;
        }
    }

    isceSifSetDChain();

    header = (SifCmdHeader_t *)packet;
    /* Get the command handler id and determine which handler list to
       dispatch from.  */
    id = header->cid & ~SIF_CMD_ID_SYSTEM;

    if (header->cid & SIF_CMD_ID_SYSTEM) {
        if ((u32)id < cmd_data->nr_sys_handlers)
            if (cmd_data->sys_cmd_handlers[id].handler)
                cmd_data->sys_cmd_handlers[id].handler(packet, cmd_data->sys_cmd_handlers[id].harg);
    } else {
        if ((u32)id < cmd_data->nr_usr_handlers)
            if (cmd_data->usr_cmd_handlers[id].handler)
                cmd_data->usr_cmd_handlers[id].handler(packet, cmd_data->usr_cmd_handlers[id].harg);
    }

out:
    ExitHandler();
    return 0;
}
#endif

#ifdef F_sif_cmd_main
static u8 pktbuf[CMD_PACKET_MAX] __attribute__((aligned(64))) __attribute__((no_reorder));
/* Define this so that in the unlikely case another SIF implementation decides
   to use it, it won't crash.  Otherwise unused.  */
static u8 sif_unused[64] __attribute__((aligned(64))) __attribute__((no_reorder));
static struct ca_pkt sif_cmd_ca_pkt __attribute__((aligned(64))) __attribute__((no_reorder));
static int sif0_id __attribute__((no_reorder));
struct cmd_data _sif_cmd_data __attribute__((no_reorder));
static SifCmdSysHandlerData_t sys_cmd_handlers[SYS_CMD_HANDLER_MAX] __attribute__((no_reorder));
static int sregs[32] __attribute__((no_reorder));

struct ca_pkt
{
    SifCmdHeader_t header;
    void *buf;
};

static void change_addr(void *packet, void *harg)
{
    struct cmd_data *cmd_data = (struct cmd_data *)harg;
    struct ca_pkt *pkt        = (struct ca_pkt *)packet;

    cmd_data->iopbuf = pkt->buf;
}

struct sr_pkt
{
    SifCmdHeader_t header;
    u32 sreg;
    int val;
};

static void set_sreg(void *packet, void *harg)
{
    struct cmd_data *cmd_data = (struct cmd_data *)harg;
    struct sr_pkt *pkt        = (struct sr_pkt *)packet;

    cmd_data->sregs[pkt->sreg] = pkt->val;
}

void sceSifInitCmd(void)
{
    int i;
    if (HasIopRebootedSinceLastCall())
        sceSifExitCmd();

    if (sif0_id > 0)
        return;

    DI();

    _sif_cmd_data.pktbuf           = UNCACHED_SEG(pktbuf);
    _sif_cmd_data.unused           = UNCACHED_SEG(sif_unused);
    _sif_cmd_data.sys_cmd_handlers = sys_cmd_handlers;
    _sif_cmd_data.nr_sys_handlers  = SYS_CMD_HANDLER_MAX;
    _sif_cmd_data.usr_cmd_handlers = NULL;
    _sif_cmd_data.nr_usr_handlers  = 0;
    _sif_cmd_data.sregs            = sregs;

    for (i = 0; i < SYS_CMD_HANDLER_MAX; i++) {
        _sif_cmd_data.sys_cmd_handlers[i].handler = NULL;
        _sif_cmd_data.sys_cmd_handlers[i].harg    = NULL;
    }

    for (i = 0; i < 32; i++)
        _sif_cmd_data.sregs[i] = 0;

    _sif_cmd_data.sys_cmd_handlers[0].handler = change_addr;
    _sif_cmd_data.sys_cmd_handlers[0].harg    = &_sif_cmd_data;
    _sif_cmd_data.sys_cmd_handlers[1].handler = set_sreg;
    _sif_cmd_data.sys_cmd_handlers[1].harg    = &_sif_cmd_data;

    EI();
    FlushCache(0);

    if (_lw(DMAC_COMM_STAT) & STAT_SIF0)
        _sw(STAT_SIF0, DMAC_COMM_STAT);

    // If SIF0 (IOP -> EE) is not enabled, enable it.
    if (!(_lw(DMAC_SIF0_CHCR) & CHCR_STR))
        sceSifSetDChain();

    sif0_id = AddDmacHandler(DMAC_SIF0, &_SifCmdIntHandler, 0);
    EnableDmac(DMAC_SIF0);


    _sif_cmd_data.iopbuf = (void *)sceSifGetReg(SIF_SYSREG_SUBADDR);
    if (_sif_cmd_data.iopbuf) {
        /* IOP SIF CMD is already initialized, so give it our new
           receive address.  */
        sif_cmd_ca_pkt.buf = _sif_cmd_data.pktbuf;
        sceSifSendCmd(SIF_CMD_CHANGE_SADDR, &sif_cmd_ca_pkt, sizeof(sif_cmd_ca_pkt), NULL, NULL, 0);
    } else {
        /* Sync with the IOP side's SIFCMD implementation. */
        while (!(sceSifGetReg(SIF_REG_SMFLAG) & SIF_STAT_CMDINIT))
            ;

        _sif_cmd_data.iopbuf = (void *)sceSifGetReg(SIF_REG_SUBADDR);
        sceSifSetReg(SIF_SYSREG_SUBADDR, (u32)_sif_cmd_data.iopbuf);
        /* See the note above about struct cmd_data, and the use of
           this register.  */
        sceSifSetReg(SIF_SYSREG_MAINADDR, (u32)&_sif_cmd_data);
        sif_cmd_ca_pkt.header.opt = 0; // SIFCMD initialization on the IOP (opt = 0)
        sif_cmd_ca_pkt.buf        = _sif_cmd_data.pktbuf;
        sceSifSendCmd(SIF_CMD_INIT_CMD, &sif_cmd_ca_pkt, sizeof(sif_cmd_ca_pkt), NULL, NULL, 0);
    }
}

void sceSifExitCmd(void)
{
    if (sif0_id > 0) {
        DisableDmac(DMAC_SIF0);
        RemoveDmacHandler(DMAC_SIF0, sif0_id);
        sif0_id = 0;
    }
}
#endif

#ifdef F_sceSifSetCmdBuffer
void sceSifSetCmdBuffer(SifCmdHandlerData_t *db, int size)
{
    _sif_cmd_data.usr_cmd_handlers = db;
    _sif_cmd_data.nr_usr_handlers  = size;
}
#endif

#ifdef F_sceSifSetSysCmdBuffer
void sceSifSetSysCmdBuffer(SifCmdSysHandlerData_t *db, int size)
{
    _sif_cmd_data.sys_cmd_handlers = db;
    _sif_cmd_data.nr_sys_handlers = size;
}
#endif

#ifdef F_sceSifAddCmdHandler
void sceSifAddCmdHandler(int cid, SifCmdHandler_t handler, void *harg)
{
    u32 id = cid & ~SIF_CMD_ID_SYSTEM;

    if (cid & SIF_CMD_ID_SYSTEM)
    {
        _sif_cmd_data.sys_cmd_handlers[id].handler = handler;
        _sif_cmd_data.sys_cmd_handlers[id].harg    = harg;
    }
    else
    {
        _sif_cmd_data.usr_cmd_handlers[id].handler = handler;
        _sif_cmd_data.usr_cmd_handlers[id].harg    = harg;
    }
}
#endif

#ifdef F_sceSifRemoveCmdHandler
void sceSifRemoveCmdHandler(int cid)
{
    u32 id = cid & ~SIF_CMD_ID_SYSTEM;

    if (cid & SIF_CMD_ID_SYSTEM)
        _sif_cmd_data.sys_cmd_handlers[id].handler = NULL;
    else
        _sif_cmd_data.usr_cmd_handlers[id].handler = NULL;
}
#endif

#ifdef F_sceSifGetSreg
unsigned int sceSifGetSreg(int sreg)
{
    return _sif_cmd_data.sregs[sreg];
}
#endif

#ifdef F_sceSifSetSreg
void sceSifSetSreg(int sreg, unsigned int value)
{
    _sif_cmd_data.sregs[sreg] = value;
}
#endif
