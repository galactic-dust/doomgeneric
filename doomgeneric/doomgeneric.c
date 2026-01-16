#include <stdio.h>

#include "m_argv.h"

#include "doomgeneric.h"

pixel_t* DG_ScreenBuffer = NULL;

void M_FindResponseFile(void);
void D_DoomMain (void);


void doomgeneric_Create(int argc, char **argv)
{
	printf("doomgeneric_Create: Starting...\n");
	
	// save arguments
    myargc = argc;
    myargv = argv;

	printf("doomgeneric_Create: Calling M_FindResponseFile\n");
	M_FindResponseFile();

	printf("doomgeneric_Create: Allocating screen buffer\n");
	DG_ScreenBuffer = malloc(DOOMGENERIC_RESX * DOOMGENERIC_RESY * 4);
	
	if (!DG_ScreenBuffer) {
		printf("doomgeneric_Create: FAILED to allocate screen buffer!\n");
		return;
	}

	printf("doomgeneric_Create: Calling DG_Init\n");
	DG_Init();

	printf("doomgeneric_Create: Calling D_DoomMain\n");
	D_DoomMain ();
}

