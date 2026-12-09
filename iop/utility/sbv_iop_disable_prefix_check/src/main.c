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

static iop_library_t g_modload_libinfo = {NULL, NULL, 0x100, 0, "modload"};

int _start(int argc, char *argv[])
{
	u32 **modload_exports;
	u32 *funcdata;
	int state;

	(void)argc;
	(void)argv;
	CpuSuspendIntr(&state);
	modload_exports = (u32 **)QueryLibraryEntryTable(&g_modload_libinfo);
	CpuResumeIntr(state);
	if ( !modload_exports )
		return MODULE_NO_RESIDENT_END;
	funcdata = modload_exports[15];
	if ( !funcdata )
		return MODULE_NO_RESIDENT_END;
	funcdata[0] = 0x03e00008; /* jr $ra */
	funcdata[1] = 0x00001021; /* addiu $v0, $0, 0 */
	FlushIcache();
	return MODULE_NO_RESIDENT_END;
}
