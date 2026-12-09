/*
# _____     ___ ____     ___ ____
#  ____|   |    ____|   |        | |____|
# |     ___|   |____ ___|    ____| |    \    PS2DEV Open Source Project.
#-----------------------------------------------------------------------
# Copyright ps2dev - http://www.ps2dev.org
# Licenced under Academic Free License version 2.0
# Review ps2sdk README & LICENSE files for further details.
*/

#include <irx_imports.h>

#include <iop_mmio_hwport.h>

#ifdef index
#undef index
#endif

#define MODNAME "execeefromiop"
#ifndef MINI_DRIVER
#define M_PRINTF(format, args...) printf(MODNAME ": " format, ##args)
#else
#define M_PRINTF(format, args...)                                                                                      \
	do                                                                                                                   \
	{                                                                                                                    \
	} while ( 0 )
#endif

#ifdef DEBUG
#define M_DEBUG M_PRINTF
#else
#define M_DEBUG(format, args...)                                                                                       \
	do                                                                                                                   \
	{                                                                                                                    \
	} while ( 0 )
#endif

typedef struct ee_sifcmd_data_
{
	void *pktbuf;
	void *unused;
	void *iopbuf;
	void *sys_cmd_handlers;
	u32 nr_sys_handlers;
	void *usr_cmd_handlers;
	u32 nr_usr_handlers;
	void *sregs;
} ee_sifcmd_data_t;

static ModuleInfo_t *search_for_module_by_name(const char *name)
{
	ModuleInfo_t *image_info;

	for ( image_info = GetLoadcoreInternalData()->image_info; image_info && strcmp(name, image_info->name);
				image_info = image_info->next )
		;
	return image_info;
}

static int *sif_send_eebuf_ptr;

static u8 g_tmpbuf[0xc00] __attribute__((aligned(16)));

static int copy_args(u8 *buf, u32 buf_size, u32 base_addr, u32 *out_pfn, const char *filename, int argc, char *argv[])
{
	u32 eetmp;
	u32 ptr_offset;
	int len;
	int i;

	ptr_offset = (16 * sizeof(u32));
	if ( argc > 15 )
	{
		M_DEBUG("E: too many argc\n");
		return 1;
	}
	eetmp = base_addr + ptr_offset;
	memcpy(buf, &eetmp, sizeof(eetmp));
	*out_pfn = eetmp;
	len = strlen(filename) + 1;
	if ( (ptr_offset + len) >= buf_size )
	{
		M_DEBUG("E: name char too large %u %d\n", (unsigned int)ptr_offset, len);
		return 1;
	}
	memcpy(buf + ptr_offset, filename, len);
	ptr_offset += len;
	for ( i = 0; i < argc; i += 1 )
	{
		eetmp = base_addr + ptr_offset;
		memcpy(buf + (sizeof(u32) * (1 + i)), &eetmp, sizeof(eetmp));
		len = strlen(argv[i]) + 1;
		if ( (ptr_offset + len) >= buf_size )
		{
			M_DEBUG("E: arg char too large\n");
			return 1;
		}
		memcpy(buf + ptr_offset, argv[i], len);
		ptr_offset += len;
	}
	return 0;
}

#define DECODE_IMMPAIR(addr)                                                                                           \
	((u8 *)((s32)(*((u32 *)(addr)) << 16) + (s32)((s16)(u16)(*((u32 *)(((u8 *)addr) + 4)) & 0xFFFF))))

typedef struct SifCmdLoadExecPS2_
{
	SifCmdHeader_t m_hdr;
	u32 m_filename_ptr;
	u32 m_num_args;
	u32 m_args_ptr;
} SifCmdLoadExecPS2_t;

typedef struct SifCmdSetEPC_
{
	SifCmdHeader_t m_hdr;
	u32 m_target_epc;
} SifCmdSetEPC_t;

#define HI16(reg, addr) (0x3c000000 | ((reg & 0x1F) << 16) | (((addr) >> 16) & 0xffff)) /* lui reg, HI(addr) */
#define LO16(reg, addr)                                                                                                \
	(0x34000000 | ((reg & 0x1F) << 16) | ((reg & 0x1F) << 21) | ((addr) & 0xffff)) /* ori reg, LO(addr) */

int _start(int argc, char *argv[])
{
	const ModuleInfo_t *sifcmd_module;
	int *sifcmd_bss_ptr;
	u32 ee_sif_cmd_data_addr;
	u32 ee_intr_stk_addr;
	u32 i;
	int ef;
	u32 eebuf_ptr;
	u32 subaddr;
	u32 *eebuf_mem;
	int trid;
	int state;
	SifDmaTransfer_t dmat[1];
	u32 pfn;
	SifCmdSRegData_t *spkt;
	SifCmdSetEPC_t *epkt;
	SifRpcReceiveData_t rdata;
	ee_sifcmd_data_t sifcmd_data;

	// Search for SIFCMD data on IOP
	ef = GetSystemStatusFlag();
	subaddr = sceSifGetSubAddr();
	sifcmd_module = search_for_module_by_name("IOP_SIF_rpc_interface");
	if ( !sifcmd_module )
	{
		M_DEBUG("E: SIFCMD module not found\n");
		return MODULE_NO_RESIDENT_END;
	}
	sifcmd_bss_ptr =
		(int *)((u32)sifcmd_module->text_start + (u32)sifcmd_module->text_size + (u32)sifcmd_module->data_size);
	if ( !sifcmd_bss_ptr )
	{
		M_DEBUG("E: SIFCMD BSS pointer error\n");
		return MODULE_NO_RESIDENT_END;
	}
	sif_send_eebuf_ptr = NULL;
	for ( i = 8; i < (sifcmd_module->bss_size / sizeof(sifcmd_bss_ptr[0])); i += 1 )
	{
		if (
			sifcmd_bss_ptr[i /* m_ef */] == ef && sifcmd_bss_ptr[i - 1 /* m_sregs_ptr */]
			&& sifcmd_bss_ptr[i - 4 /* m_nr_sys_handlers */] <= 0xAAAA && sifcmd_bss_ptr[i - 5 /* m_sys_cmd_handlers */]
			&& sifcmd_bss_ptr[i - 7 /* m_sys_buffer */] && sifcmd_bss_ptr[i - 8] == (int)subaddr )
		{
			sif_send_eebuf_ptr = &sifcmd_bss_ptr[i - 6];
			break;
		}
	}
	if ( !sif_send_eebuf_ptr )
	{
		M_DEBUG("E: IOP SIFCMD data not found\n");
		return MODULE_NO_RESIDENT_END;
	}
	eebuf_ptr = *sif_send_eebuf_ptr;
	if ( !eebuf_ptr )
	{
		M_DEBUG("E: IOP SIFCMD EE buffer pointer not initialized\n");
		return MODULE_NO_RESIDENT_END;
	}
	// Search for SIFCMD data on EE
	memset(&g_tmpbuf, 0, sizeof(g_tmpbuf));
	eebuf_mem = (u32 *)g_tmpbuf;
	if ( sceSifGetOtherData(&rdata, (void *)(eebuf_ptr - 512), eebuf_mem, 1024, 0) < 0 )
	{
		M_DEBUG("E: Unable to get EE buffer\n");
		return MODULE_NO_RESIDENT_END;
	}
	ee_sif_cmd_data_addr = 0;
	for ( i = 7; i < (1024 / sizeof(eebuf_mem[0])); i += 1 )
	{
		if (
			eebuf_mem[i - 5 /* iopbuf */] == subaddr && eebuf_mem[i - 6 /* unused */]
			&& eebuf_mem[i - 7 /* pktbuf */] == (u32)eebuf_ptr && eebuf_mem[i - 3 /* nr_sys_handlers */] <= 0xAAAA
			&& eebuf_mem[i - 4 /* sys_cmd_handlers */] && eebuf_mem[i /* sregs */] )
		{
			ee_sif_cmd_data_addr = ((eebuf_ptr - 512) + ((i - 7) * 4));
			memcpy(&sifcmd_data, &eebuf_mem[i - 7], sizeof(sifcmd_data));
			break;
		}
	}
	if ( !ee_sif_cmd_data_addr )
	{
		M_DEBUG("E: EE SIFCMD data not found\n");
		return MODULE_NO_RESIDENT_END;
	}
	// Get interrupt stack pointer from EE kernel entrypoint function
	eebuf_mem = (u32 *)g_tmpbuf;
	if ( sceSifGetOtherData(&rdata, (void *)0x80001000, eebuf_mem, 64, 0) < 0 )
	{
		M_DEBUG("E: Unable to get EE buffer\n");
		return MODULE_NO_RESIDENT_END;
	}
	ee_intr_stk_addr = (u32)(DECODE_IMMPAIR(((u8 *)eebuf_mem) + 0x20) - 0x2000);
	// Setup filename and arguments
	memset(&g_tmpbuf, 0, sizeof(g_tmpbuf));
	dmat[0].src = (void *)&g_tmpbuf[0];
	dmat[0].dest = (void *)0xA0075400; /* The TLB patch uses this adddress for argument storage */
	dmat[0].size = 0xc00;
	dmat[0].attr = 0;
	if ( copy_args(g_tmpbuf, sizeof(g_tmpbuf), (u32)(dmat[0].dest), &pfn, argv[1], argc - 2, &argv[2]) )
	{
		M_DEBUG("E: arg overflow\n");
		return MODULE_NO_RESIDENT_END;
	}
	CpuSuspendIntr(&state);
	while ( !(trid = sceSifSetDma(dmat, sizeof(dmat) / sizeof(dmat[0]))) )
		;
	CpuResumeIntr(state);
	while ( sceSifDmaStat(trid) >= 0 )
		;
	// Setup LoadExecPS2 payload code
	memset(&g_tmpbuf, 0, sizeof(g_tmpbuf));
	((u32 *)g_tmpbuf)[0x0] = HI16(4, pfn);                       /* lui $a0, ... */
	((u32 *)g_tmpbuf)[0x1] = LO16(4, pfn);                       /* ori $a0, ... */
	((u32 *)g_tmpbuf)[0x2] = HI16(5, argc - 2);                  /* lui $a1, ... */
	((u32 *)g_tmpbuf)[0x3] = LO16(5, argc - 2);                  /* ori $a1, ... */
	((u32 *)g_tmpbuf)[0x4] = HI16(6, ((u32)(dmat[0].dest) + 4)); /* lui $a2, ... */
	((u32 *)g_tmpbuf)[0x5] = LO16(6, ((u32)(dmat[0].dest) + 4)); /* ori $a2, ... */
	((u32 *)g_tmpbuf)[0x6] = 0x00000000;                         /* nop */
	((u32 *)g_tmpbuf)[0x7] = 0x24030006;                         /* li $v1, 6 -> LoadExecPS2 */
	((u32 *)g_tmpbuf)[0x8] = 0x0000000C;                         /* syscall */
	((u32 *)g_tmpbuf)[0x9] = 0x03E00008;                         /* jr $ra */
	((u32 *)g_tmpbuf)[0xa] = 0x00000000;                         /* nop */
	dmat[0].src = (void *)&g_tmpbuf[0];
	dmat[0].dest = sifcmd_data.unused;
	dmat[0].size = 0x40;
	dmat[0].attr = 0;
	CpuSuspendIntr(&state);
	while ( !(trid = sceSifSetDma(dmat, sizeof(dmat) / sizeof(dmat[0]))) )
		;
	CpuResumeIntr(state);
	while ( sceSifDmaStat(trid) >= 0 )
		;
	// Setup INTC/DMAC disable, EPC jump and idle thread standby code in beginning of interrupt stack
	memset(&g_tmpbuf, 0, sizeof(g_tmpbuf));
	((u32 *)g_tmpbuf)[0x00] = 0x3c02b000; /* lui	v0,0xb000 */
	((u32 *)g_tmpbuf)[0x01] = 0x3c0503ff; /* lui	a1,0x3ff */
	((u32 *)g_tmpbuf)[0x02] = 0x3442e010; /* ori	v0,v0,0xe010 */
	((u32 *)g_tmpbuf)[0x03] = 0x8c430000; /* lw	v1,0(v0) */
	((u32 *)g_tmpbuf)[0x04] = 0x00651824; /* and	v1,v1,a1 */
	((u32 *)g_tmpbuf)[0x05] = 0xac430000; /* sw	v1,0(v0) */
	((u32 *)g_tmpbuf)[0x06] = 0x0000000f; /* sync */
	((u32 *)g_tmpbuf)[0x07] = 0x8c431000; /* lw	v1,4096(v0) */
	((u32 *)g_tmpbuf)[0x08] = 0x3063dffd; /* andi	v1,v1,0xdffd */
	((u32 *)g_tmpbuf)[0x09] = 0xac431000; /* sw	v1,4096(v0) */
	((u32 *)g_tmpbuf)[0x0a] = 0x0000000f; /* sync */
	((u32 *)g_tmpbuf)[0x0b] = 0x3c038000; /* lui	v1,0x8000 */
	((u32 *)g_tmpbuf)[0x0c] = 0x3c060fff; /* lui	a2,0xfff */
	((u32 *)g_tmpbuf)[0x0d] = 0x8c621040; /* lw	v0,4160(v1) */
	((u32 *)g_tmpbuf)[0x0e] = 0x34c6fffc; /* ori	a2,a2,0xfffc */
	((u32 *)g_tmpbuf)[0x0f] = 0x00021080; /* sll	v0,v0,0x2 */
	((u32 *)g_tmpbuf)[0x10] = 0x8c651020; /* lw	a1,4128(v1) */
	((u32 *)g_tmpbuf)[0x11] = 0x00461024; /* and	v0,v0,a2 */
	((u32 *)g_tmpbuf)[0x12] = 0x00052c00; /* sll	a1,a1,0x10 */
	((u32 *)g_tmpbuf)[0x13] = 0x00431021; /* addu	v0,v0,v1 */
	((u32 *)g_tmpbuf)[0x14] = 0x84661024; /* lh	a2,4132(v1) */
	((u32 *)g_tmpbuf)[0x15] = 0x8c430068; /* lw	v1,104(v0) */
	((u32 *)g_tmpbuf)[0x16] = 0x00a62821; /* addu	a1,a1,a2 */
	((u32 *)g_tmpbuf)[0x17] = 0x8c870010; /* lw	a3,16(a0) */
	((u32 *)g_tmpbuf)[0x18] = 0x00031c00; /* sll	v1,v1,0x10 */
	((u32 *)g_tmpbuf)[0x19] = 0x8446006c; /* lh	a2,108(v0) */
	((u32 *)g_tmpbuf)[0x1a] = 0x00661821; /* addu	v1,v1,a2 */
	((u32 *)g_tmpbuf)[0x1b] = 0x8c440054; /* lw	a0,84(v0) */
	((u32 *)g_tmpbuf)[0x1c] = 0x8c460058; /* lw	a2,88(v0) */
	((u32 *)g_tmpbuf)[0x1d] = 0xaca7fff0; /* sw	a3,-16(a1) */
	((u32 *)g_tmpbuf)[0x1e] = 0x8c620000; /* lw	v0,0(v1) */
	((u32 *)g_tmpbuf)[0x1f] = 0x14400009; /* bnez	v0,a4 */
	((u32 *)g_tmpbuf)[0x20] = 0x00000000; /* nop */
	((u32 *)g_tmpbuf)[0x21] = 0x00063400; /* sll	a2,a2,0x10 */
	((u32 *)g_tmpbuf)[0x22] = 0x00041400; /* sll	v0,a0,0x10 */
	((u32 *)g_tmpbuf)[0x23] = 0x00063403; /* sra	a2,a2,0x10 */
	((u32 *)g_tmpbuf)[0x24] = 0x24050001; /* li	a1,1 */
	((u32 *)g_tmpbuf)[0x25] = 0x00461021; /* addu	v0,v0,a2 */
	((u32 *)g_tmpbuf)[0x26] = 0x8c440000; /* lw	a0,0(v0) */
	((u32 *)g_tmpbuf)[0x27] = 0x10850004; /* beq	a0,a1,b0 */
	((u32 *)g_tmpbuf)[0x28] = 0x00000000; /* nop */
	((u32 *)g_tmpbuf)[0x29] = 0x03e00008; /* jr	ra */
	((u32 *)g_tmpbuf)[0x2a] = 0x00000000; /* nop */
	((u32 *)g_tmpbuf)[0x2b] = 0x00000000; /* nop */
	((u32 *)g_tmpbuf)[0x2c] = 0x24050002; /* li	a1,2 */
	((u32 *)g_tmpbuf)[0x2d] = 0xac450000; /* sw	a1,0(v0) */
	((u32 *)g_tmpbuf)[0x2e] = 0xac640000; /* sw	a0,0(v1) */
	((u32 *)g_tmpbuf)[0x2f] = 0xac44004c; /* sw	a0,76(v0) */
	((u32 *)g_tmpbuf)[0x30] = 0x03e00008; /* jr	ra */
	((u32 *)g_tmpbuf)[0x31] = 0xac400060; /* sw	zero,96(v0) */
	dmat[0].src = (void *)&g_tmpbuf[0];
	dmat[0].dest = (void *)ee_intr_stk_addr;
	dmat[0].size = 0xD0;
	dmat[0].attr = 0;
	while ( !(trid = sceSifSetDma(dmat, sizeof(dmat) / sizeof(dmat[0]))) )
		;
	while ( sceSifDmaStat(trid) >= 0 )
		;
	// Overwrite unused SIF_CMD_CHANGE_SADDR command handler
	memset(&g_tmpbuf, 0, sizeof(g_tmpbuf));
	spkt = (SifCmdSRegData_t *)&g_tmpbuf;
	spkt->index = ((u32)sifcmd_data.sys_cmd_handlers - (u32)sifcmd_data.sregs) / sizeof(u32);
	spkt->value = (u32)ee_intr_stk_addr | 0x20000000 | 0x80000000; /* pointer to payload in uncached, kernel segment */
	while ( !(trid = sceSifSendCmd(SIF_CMD_SET_SREG, spkt, sizeof(*spkt), NULL, NULL, 0)) )
		;
	while ( sceSifDmaStat(trid) >= 0 )
		;
	// Execute SIFCMD
	epkt = (SifCmdSetEPC_t *)&g_tmpbuf;
	epkt->m_target_epc = (u32)sifcmd_data.unused | 0x20000000; /* pointer to payload in uncached segment */
	while ( !(trid = sceSifSendCmd(SIF_CMD_CHANGE_SADDR, epkt, sizeof(*epkt), NULL, NULL, 0)) )
		;
	while ( sceSifDmaStat(trid) >= 0 )
		;
	M_DEBUG("S: Successfully executed\n");
	return MODULE_NO_RESIDENT_END;
}
