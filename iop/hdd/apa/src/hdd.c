/*
# _____     ___ ____     ___ ____
#  ____|   |    ____|   |        | |____|
# |     ___|   |____ ___|    ____| |    \    PS2DEV Open Source Project.
#-----------------------------------------------------------------------
# Copyright 2001-2004, ps2dev - http://www.ps2dev.org
# Licenced under Academic Free License version 2.0
# Review ps2sdk README & LICENSE files for further details.
#
# Start Up routines
*/

#include <stdio.h>
#ifdef _IOP
#include <sysclib.h>
#include <loadcore.h>
#else
#include <string.h>
#include <stdlib.h>
#endif
#ifdef APA_USE_ATAD
#include <atad.h>
#endif
#ifdef APA_USE_DEV9
#include <dev9.h>
#endif
#include <errno.h>
#include <irx.h>
#include <iomanX.h>
#include <hdd-ioctl.h>

#include <libapa.h>
#include "hdd.h"
#include "hdd_fio.h"
#include "hdd_blkio.h"

#ifdef _IOP
IRX_ID("hdd_driver", APA_MODVER_MAJOR, APA_MODVER_MINOR);
#endif

IOMANX_RETURN_VALUE_IMPL(EPERM);

static iomanX_iop_device_ops_t hddOps={
	&hddInit, // init
	&hddDeinit, // deinit
	&hddFormat, // format
	&hddOpen, // open
	&hddClose, // close
	&hddRead, // read
	&hddWrite, // write
	&hddLseek, // lseek
	IOMANX_RETURN_VALUE(EPERM), // ioctl
	&hddRemove, // remove
	IOMANX_RETURN_VALUE(EPERM), // mkdir
	IOMANX_RETURN_VALUE(EPERM), // rmdir
	&hddDopen, // dopen
	&hddClose, // dclose
	&hddDread, // dread
	&hddGetStat, // getstat
	IOMANX_RETURN_VALUE(EPERM), // chstat
	&hddReName, // rename
	IOMANX_RETURN_VALUE(EPERM), // chdir
	IOMANX_RETURN_VALUE(EPERM), // sync
	hddMount, // mount
	hddUmount, // umount
	IOMANX_RETURN_VALUE_S64(EPERM), // lseek64
	&hddDevctl, // devctl
	IOMANX_RETURN_VALUE(EPERM), // symlink
	IOMANX_RETURN_VALUE(EPERM), // readlink
	&hddIoctl2, // ioctl2
};
static iomanX_iop_device_t hddFioDev={
	"hdd",
	IOP_DT_BLOCK | IOP_DT_FSEXT,
	1,
	"HDD",
	&hddOps,
};
#ifdef APA_SUPPORT_BHDD
static iomanX_iop_device_t bhddFioDev={
	"bhdd",
	IOP_DT_BLOCK | IOP_DT_FSEXT,
	1,
	"HDD",
	&hddOps,
};
#endif

apa_device_t hddDevices[BLKIO_MAX_VOLUMES];

extern int apaMaxOpen;
extern hdd_file_slot_t *hddFileSlots;

static int inputError(char *input);
#ifdef APA_USE_ATAD
static int unlockDrive(s32 device);
#endif
#ifdef APA_USE_DEV9
static void hddShutdownCb(void);
#endif
static int hddInitError(void);

int hddCheckPartitionMax(s32 device, u32 size)
{
	// TODO: In DVRP firmware, this check always succeeds
	return (hddDevices[device].partitionMaxSize >= size) ? 0 : -EINVAL;
}

apa_cache_t *hddAddPartitionHere(s32 device, const apa_params_t *params, u32 *emptyBlocks,
				u32 sector, int *err)
{
	apa_cache_t	*clink_this;
	apa_cache_t	*clink_next;
	apa_cache_t	*clink_new;
	apa_header_t	*header;
	u32			i;
	u32			tmp, some_size, part_end;
	u32			tempSize;
    u32			minsize = 0x3FFFF; // 128MB
#ifdef APA_8MB_PARTITION_SIZE
    minsize = 0x3FFF; // 8Mb
#endif

	// walk empty blocks in case can use one :)
	for(i=0;i< 32;i++)
	{
		if((u32)(1 << i) >= params->size && emptyBlocks[i]!=0)
			return apaInsertPartition(device, params, emptyBlocks[i], err);
	}
	clink_this=apaCacheGetHeader(device, sector, APA_IO_MODE_READ, err);
	header=clink_this->header;
	part_end=header->start+header->length;
	some_size=(part_end%params->size);
	tmp = some_size ? params->size - some_size : 0;

	if(hddDevices[device].totalLBA < (part_end + params->size + tmp)
		//Non-SONY: when dealing with large disks, this check may overflow (therefore, check for overflows!).
		|| (part_end < sector))
	{
		*err=-ENOSPC;
		apaCacheFree(clink_this);
		return NULL;
	}

	if((clink_next=apaCacheGetHeader(device, APA_SECTOR_MBR, APA_IO_MODE_READ, err))==NULL)
	{
		apaCacheFree(clink_this);
		return NULL;
	}

	while(part_end%params->size)
	{
		tempSize=params->size>>1;
		// Non-SONY: an end that is not a multiple of the smallest size can never
		// be aligned; give up instead of looping forever.
		if(part_end%(minsize+1))
		{
			*err=-EINVAL;
			apaCacheFree(clink_this);
			apaCacheFree(clink_next);
			return NULL;
		}
		while (minsize < tempSize) // 128MB
		{
			if(!(part_end%tempSize))
			{
				clink_new=apaRemovePartition(device, part_end, 0,
					clink_this->header->start, tempSize);
				clink_this->header->next=part_end;
				clink_this->flags|=APA_CACHE_FLAG_DIRTY;
				clink_next->header->prev=clink_new->header->start;
				part_end+=tempSize;
				clink_next->flags|=APA_CACHE_FLAG_DIRTY;
				apaCacheFlushAllDirty(device);
				apaCacheFree(clink_this);
				clink_this=clink_new;
				break;
			}
			tempSize>>=1;
		}
	}
	if((clink_new=apaFillHeader(device, params, part_end, 0, clink_this->header->start,
		params->size, err))!=NULL)
	{
		clink_this->header->next=part_end;
		clink_this->flags|=APA_CACHE_FLAG_DIRTY;
		clink_next->header->prev=clink_new->header->start;
		clink_next->flags|=APA_CACHE_FLAG_DIRTY;
		apaCacheFlushAllDirty(device);
	}
	apaCacheFree(clink_this);
	apaCacheFree(clink_next);
	return clink_new;
}

static int inputError(char *input)
{
	APA_PRINTF(APA_DRV_NAME": Error: Usage: %s [-o <apaMaxOpen>] [-n <maxcache>]\n", input);
	return MODULE_NO_RESIDENT_END;
}

static void printStartup(void)
{
	APA_PRINTF(APA_DRV_NAME": PS2 APA Driver v%d.%d (c) 2003 Vector\n", APA_MODVER_MAJOR, APA_MODVER_MINOR);
	return;
}

#ifdef APA_USE_ATAD
static int unlockDrive(s32 device)
{
	int rv;
	u8 id[32];
	if((rv=apaGetIlinkID(id))==0)
		return sceAtaSecurityUnLock(device, id);
	return rv;
}
#endif

#ifdef _IOP
int APA_ENTRYPOINT(int argc, char *argv[], void *startaddr, ModuleInfo_t *mi)
#else
int APA_ENTRYPOINT(int argc, char *argv[])
#endif
{
	int 	i, ret;
	char	*input;
	int		cacheSize=3;
	apa_ps2time_t tm;
#ifdef APA_USE_ATAD
	ata_devinfo_t *hddInfo;
#endif

#ifdef _IOP
	(void)startaddr;
	if (argc < 0)
	{
		for ( i = 0; i < apaMaxOpen; i += 1 )
		{
			if ( hddFileSlots[i].f )
			{
				APA_PRINTF(APA_DRV_NAME": error: can't stop module(fd busy)\n");
				return MODULE_REMOVABLE_END;
			}
		}
#ifdef APA_USE_DEV9
		Dev9RegisterPowerOffHandler(0, NULL);
#endif
		iomanX_DelDrv(hddFioDev.name);
#ifdef APA_SUPPORT_BHDD
		iomanX_DelDrv(bhddFioDev.name);
#endif
		if (hddFileSlots)
		{
			apaFreeMem(hddFileSlots);
		}
		apaCacheDeinit();
		APA_PRINTF(APA_DRV_NAME": stopped module\n");
		return MODULE_NO_RESIDENT_END;
	}
#endif

	printStartup();

	if((input=strrchr(argv[0], '/')))
		input++;
	else
		input=argv[0];

	argc--; argv++;
	while(argc)
	{
		if(argv[0][0] != '-')
			break;
		if(strcmp("-o", argv[0])==0)
		{
			argc--; argv++;
			if(!argc)
				return inputError(input);
			i=strtol(argv[0], 0, 10);
			if(i-1<32)
				apaMaxOpen=i;
		}
		else if(strcmp("-n", argv[0])==0)
		{
			argc--; argv++;
			if(!argc)
				return inputError(input);
			i=strtol(*argv, 0, 10);
			if(cacheSize<i)
				cacheSize=i;
		}
		argc--; argv++;
	}

	APA_PRINTF(APA_DRV_NAME": max open = %d, %d buffers\n", apaMaxOpen, cacheSize);
#ifdef APA_USE_DEV9
	if(Dev9RegisterPowerOffHandler(0, &hddShutdownCb) != 0)
	{
		APA_PRINTF(APA_DRV_NAME": error: dev9 may not be resident.\n");
		return hddInitError();
	}
#endif

	if(apaGetTime(&tm) != 0)
	{
		APA_PRINTF(APA_DRV_NAME": error: could not get date.\n");
		return hddInitError();
	}

	APA_PRINTF(APA_DRV_NAME": %02d:%02d:%02d %02d/%02d/%d\n",
		tm.hour, tm.min, tm.sec, tm.month, tm.day, tm.year);
	memset(&hddDevices, 0, sizeof(hddDevices));
	for(i = 0; i < BLKIO_MAX_VOLUMES; i++)
	{
		hddDevices[i].status = 3;
#ifdef APA_USE_ATAD
		if(!(hddInfo=sceAtaInit(i)))
		{
			APA_PRINTF(APA_DRV_NAME": Error: ata initialization failed.\n");
			return hddInitError();
		}
		if(hddInfo->exists!=0 && hddInfo->has_packet==0)
		{
				hddDevices[i].status--;
				hddDevices[i].totalLBA=hddInfo->total_sectors;
				hddDevices[i].partitionMaxSize=apaGetPartitionMax(hddInfo->total_sectors);
				if(unlockDrive(i)==0)
					hddDevices[i].status--;
				APA_PRINTF(APA_DRV_NAME": disk%d: 0x%08lx sectors, max 0x%08lx\n", i,
					hddDevices[i].totalLBA, hddDevices[i].partitionMaxSize);
		}
#endif
	}
	hddFileSlots=apaAllocMem(apaMaxOpen*sizeof(hdd_file_slot_t));
	ret = (hddFileSlots == NULL) ? -ENOMEM : 0;
	if(ret != 0)
	{
		APA_PRINTF(APA_DRV_NAME": error: file descriptor initialization failed.\n");
		return hddInitError();
	}

	memset(hddFileSlots, 0, apaMaxOpen*sizeof(hdd_file_slot_t));

	if(apaCacheInit(cacheSize) != 0)
	{
		APA_PRINTF(APA_DRV_NAME": error: cache buffer initialization failed.\n");
		return hddInitError();
	}

#ifdef APA_USE_ATAD
	for(i=0;i < BLKIO_MAX_VOLUMES;i++)
	{
		if(hddDevices[i].status<2)
		{
			// Non-SONY: check the format before replaying the journal, so a disk that is not APA-formatted is never written to (#726). An unformatted drive's journal buffer is only set up in memory.
			if(apaGetFormat(i, &hddDevices[i].format))
			{
				if(apaJournalRestore(i) != 0)
				{
					APA_PRINTF(APA_DRV_NAME": error: log check failed.\n");
					return hddInitError();
				}
				hddDevices[i].status--;
			}
			else
				apaJournalInit();
			APA_PRINTF(APA_DRV_NAME": drive status %d, format version %08x\n",
				hddDevices[i].status, hddDevices[i].format);
		}
	}
#endif
	blkIoInit();
	iomanX_DelDrv(hddFioDev.name);
	if(iomanX_AddDrv(&hddFioDev) == 0)
	{
#ifdef APA_SUPPORT_BHDD
		iomanX_DelDrv(bhddFioDev.name);
		if(iomanX_AddDrv(&bhddFioDev) == 0)
#endif
		{
#if defined(APA_XOSD_VER)
			APA_PRINTF(APA_DRV_NAME": version %04x driver start. This is XOSD LBA48 VERSION !!!!!!!!!!!\n", IRX_VER(APA_MODVER_MAJOR, APA_MODVER_MINOR));
#elif defined(APA_OSD_VER)
			APA_PRINTF(APA_DRV_NAME": version %04x driver start. This is OSD version!\n", IRX_VER(APA_MODVER_MAJOR, APA_MODVER_MINOR));
#else
			APA_PRINTF(APA_DRV_NAME": version %04x driver start.\n", IRX_VER(APA_MODVER_MAJOR, APA_MODVER_MINOR));
#endif
#ifdef _IOP
			if (mi && ((mi->newflags & 2) != 0))
				mi->newflags |= 0x10;
#endif
			return MODULE_RESIDENT_END;
		}
	}
	{
		APA_PRINTF(APA_DRV_NAME": error: add device failed.\n");
		return hddInitError();
	}
}

#ifdef APA_USE_DEV9
static void hddShutdownCb(void)
{
	int i;

	for(i = 0; i < BLKIO_MAX_VOLUMES; i++)
	{
		if(hddDevices[i].status == 0)
			blkIoSmartSaveAttr(i);
	}
}
#endif

static int hddInitError(void)
{
#ifdef APA_USE_DEV9
	Dev9RegisterPowerOffHandler(0, NULL);
#endif
	return MODULE_NO_RESIDENT_END;
}
