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

#define MODNAME "rebootnoop"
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

typedef struct reboot_variables_
{
	int system_status_flag;
	int mode;
	char arg[80];
} reboot_variables_t;

static reboot_variables_t *reboot_variables;

static ModuleInfo_t *search_for_module_by_name(const char *name)
{
	ModuleInfo_t *image_info;

	for ( image_info = GetLoadcoreInternalData()->image_info; image_info && strcmp(name, image_info->name);
				image_info = image_info->next )
		;
	return image_info;
}

static SifCmdSRegData_t g_spkt __attribute__((aligned(16)));

// From RDB thmon
/* 17x4 = 68 */
typedef struct ThreadInfo
{
	unsigned int attr;
	unsigned int option;
	int status;
	void *entry;
	void *stack;
	int stackSize;
	void *gpReg;
	int initPriority;
	int currentPriority;
	int waitType;
	int waitId;
	int wakeupCount;
	unsigned long int *regContext;
	int reserved1;
	int reserved2;
	int reserved3;
	int reserved4;
} t_ThreadInfo;

struct ThbaseLinkedList
{
	struct ThbaseLinkedList *next;
	struct ThbaseLinkedList *prev;
};

#define LINKED_LIST_TAG_UNKNOWN 0x0000
#define LINKED_LIST_TAG_SYS 0x7F01
#define LINKED_LIST_TAG_SEMA 0x7F02
#define LINKED_LIST_TAG_THREAD 0x7F03
#define LINKED_LIST_TAG_MSGBX 0x7F04
#define LINKED_LIST_TAG_VPOOL 0x7F05
#define LINKED_LIST_TAG_FPOOL 0x7F06

/* 0x50 */
struct Thbase_TCB
{
	struct ThbaseLinkedList link; /* 0x00 - 0x04 */
	unsigned short int tag;       /* 0x08 */
	unsigned short int ThreadID;  /* 0x0A */
	unsigned char status;         /* 0x0C */
	unsigned char unknown4;
	unsigned short int priority; /* 0x0E */

	unsigned long int *regs; /* 0x10 */
	unsigned int unknown6;
	unsigned int unknown7;

	unsigned short int WaitType; /* 0x1C */
	unsigned short int unknown8;
	int WaitID;              /* 0x20 */
	struct Thbase_TCB *next; /* 0x24 */
	unsigned int unknown9;
	unsigned short int unknown10;
	unsigned short int init_priority; /* 0x2E */
	unsigned int clock_high;          /* 0x30 */
	unsigned int clock_low;           /* 0x34 */
	void *EntryPoint;                 /* 0x38 */
	void *stack;                      /* 0x3C */
	unsigned int StackSize;           /* 0x40 */
	void *gp;                         /* 0x44 */
	unsigned int attr;                /* 0x48 */
	unsigned int option;              /* 0x4C */
};

struct Thbase_AlarmInfo
{                               /* 0x20 */
	struct ThbaseLinkedList link; /* 0x00 - 0x04 */
	unsigned short int tag;       /* 0x08 */
	unsigned short int AlarmID;   /* 0x0A */
	unsigned int unknown2;
	iop_sys_clock_t clock; /* 0x10 - 0x14: The time in absolute system clock ticks. */
	void *handler;         /* 0x18 */
	void *common;          /* 0x1C */
};

typedef struct SemaInfo
{
	unsigned int attr;
	unsigned int option;
	int initCount;
	int maxCount;
	int currentCount;
	int numWaitThreads;
	int reserved1;
	int reserved2;
} iop_SemaInfo_t;

/* Assumed to be 1220 bytes long - since THREADMAN erases 1220 bytes with memset(). */
struct Thbase_internal
{
	unsigned int unknown_1;                    /* 0x00 */
	unsigned int unknown_2;                    /* 0x04 */
	unsigned int ReadyMap[4];                  /* 0x08 to 0x14 - Ready status bits for all threads. */
	unsigned int ThreadmanAttr;                /* 0x18 */
	struct ThbaseLinkedList ReadyTCBList[128]; /* 0x1C to 0x418 */
	unsigned int unknown3_1;                   /* 0x41C */
	unsigned int unknown3_2;                   /* 0x420 */
	unsigned int unknown3_3;                   /* 0x424 */
	unsigned int unknown3_4;                   /* 0x428 */

	struct Thbase_TCB *LastTCB, *FirstTCB; /* 0x42C and 0x430 */
	struct ThbaseLinkedList SemaTCBList;   /* 0x434 */
	struct ThbaseLinkedList EventTCBList;  /* 0x43C */
	struct ThbaseLinkedList MsgbxTCBList;  /* 0x444 */
	struct ThbaseLinkedList VplTCBList;    /* 0x44C */
	struct ThbaseLinkedList FplTCBList;    /* 0x454 */

	struct ThbaseLinkedList AlarmTCBList;  /* 0x45C */
	struct ThbaseLinkedList AlarmTCBList2; /* 0x464 - not sure about the purpose of this field. */

	unsigned short int LastThreadID;    /* 0x46C */
	unsigned short int LastSemaID;      /* 0x46E */
	unsigned short int LastEventFlagID; /* 0x470 */
	unsigned short int LastMbxID;       /* 0x472 */
	unsigned int padding;
	unsigned short int LastAlarmID; /* 0x478 */
	unsigned short int unknown4;
	unsigned int unknown5;                   /* 0x47C */
	struct ThbaseLinkedList SleepTCBList;    /* 0x480 */
	struct ThbaseLinkedList DelayTCBList;    /* 0x488 */
	struct ThbaseLinkedList TCBList;         /* 0x490 */
	struct ThbaseLinkedList UnknownTCBList;  /* 0x498 */
	struct ThbaseLinkedList UnknownTCBList2; /* 0x450 */

	void *ThbaseHeap;              /* 0x454 */
	unsigned int SystemStatusFlag; /* 0x458 */

	/* There are probably more fields after here. */
};

static void reboot_handler_thread(void *userdata)
{
	USE_IOP_MMIO_HWPORT();

	(void)userdata;

	for ( ;; )
	{
		WaitEventFlag(reboot_variables->system_status_flag, 0x400, 0, NULL);
		M_DEBUG("received reboot request with parameter \"%s\"\n", reboot_variables->arg);
		sceSifSetMSFlag(SIF_STAT_CMDINIT);
		// Check if reset argument is one specifed by EELOAD
		if ( !strcmp(reboot_variables->arg, "rom0:UDNL rom0:EELOADCNF") )
		{
			M_DEBUG("proceeding as no-op\n");
			// Clear the argument so that empty argument on next request will be empty
			memset(reboot_variables->arg, 0, sizeof(reboot_variables->arg));

			// Clear IOP-side SIFCMD and SIFRPC system event flag bits
			ClearEventFlag(reboot_variables->system_status_flag, ~(0x100 | 0x800));

			// Initialization from sceSifInit
			sceSifSetSMFlag(SIF_STAT_SIFINIT);

			// Initialization from EESYNC module
			sceSifSetSMFlag(SIF_STAT_BOOTEND);

			sceSifInitRpc(0);

			// Initialization from sceSifInitRpc
			memset(&g_spkt, 0, sizeof(g_spkt));
			g_spkt.index = SIF_SREG_RPCINIT;
			g_spkt.value = 1;
			sceSifSendCmd(SIF_CMD_SET_SREG, &g_spkt, sizeof(g_spkt), NULL, NULL, 0);

			M_DEBUG("received no-op reboot finished\n");
		}
		else
		{
			iop_mmio_hwport->dmac2.newch[3].chcr = 0;
			ReBootStart(reboot_variables->arg, reboot_variables->mode);
		}
		ClearEventFlag(reboot_variables->system_status_flag, ~0x400);
	}
}

int _start(int argc, char *argv[])
{
	const ModuleInfo_t *reboot_module;
	int terminated_thread;
	iop_thread_t thparam;
	int thid;
	const struct Thbase_TCB *tcb;
	const struct Thbase_internal *ThbaseInternal;

	(void)argc;
	(void)argv;
	ThbaseInternal = (const struct Thbase_internal *)GetThreadmanData();
	reboot_module = search_for_module_by_name("RebootByEE");
	if ( !reboot_module )
	{
		M_DEBUG("E: IOP REBOOT module not found\n");
		return MODULE_NO_RESIDENT_END;
	}
	reboot_variables = (reboot_variables_t *)((u32)reboot_module->text_start + (u32)reboot_module->text_size
																						+ (u32)reboot_module->data_size);
	if ( !reboot_variables )
	{
		M_DEBUG("E: IOP REBOOT BSS pointer error\n");
		return MODULE_NO_RESIDENT_END;
	}
	// Find the original thread and delete it
	terminated_thread = 0;
	for ( tcb = ThbaseInternal->LastTCB; tcb; tcb = (const struct Thbase_TCB *)tcb->next )
	{
		iop_thread_info_t thinfo;
		int cur_thid;

		cur_thid = ((tcb->ThreadID & 0x3F) << 1 | (unsigned int)tcb << 5) | 1;
		if ( ReferThreadStatus(cur_thid, &thinfo) )
			continue;
		if ( thinfo.status != THS_WAIT || thinfo.waitType != TSW_EVENTFLAG )
			continue;
		if (
			((u32)thinfo.entry < (u32)reboot_module->text_start)
			|| ((u32)thinfo.entry > ((u32)reboot_module->text_start + (u32)reboot_module->text_size)) )
			continue;
		terminated_thread = cur_thid;
		break;
	}
	if ( !terminated_thread )
	{
		M_DEBUG("E: IOP REBOOT SIFCMD thread not found\n");
		return MODULE_NO_RESIDENT_END;
	}
	TerminateThread(terminated_thread);
	DeleteThread(terminated_thread);
	thparam.attr = TH_C;
	thparam.thread = reboot_handler_thread;
	thparam.priority = 10;
	thparam.stacksize = 2048;
	thparam.option = 0;
	thid = CreateThread(&thparam);
	if ( thid <= 0 )
	{
		M_DEBUG("E: Replacement thread cannot be created\n");
		return MODULE_NO_RESIDENT_END;
	}
	StartThread(thid, NULL);
	return MODULE_RESIDENT_END;
}
