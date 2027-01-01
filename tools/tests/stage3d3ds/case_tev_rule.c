/* the check of stage3d3ds.h that every case's draws go through: a stage after the first with three colours from outside */
#include "stage3d3ds.h"

int main(void)
{
	int wrong = 0;
	C3D_TexEnv e;
	C3D_TexEnvInit(&e);
	C3D_TexEnvSrc(&e, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE1, GPU_PRIMARY_COLOR);
	const GPU_COMBINEFUNC three[] = {GPU_INTERPOLATE, GPU_MULTIPLY_ADD, GPU_ADD_MULTIPLY};
	for (int i = 0; i < 3; i++) {
		C3D_TexEnvFunc(&e, C3D_RGB, three[i]);
		wrong += !tev_three_outside(&e);
	}
	C3D_TexEnvFunc(&e, C3D_RGB, GPU_MODULATE); /* (reads two: the third is left over) */
	wrong += tev_three_outside(&e);
	C3D_TexEnvFunc(&e, C3D_RGB, GPU_INTERPOLATE);
	C3D_TexEnvSrc(&e, C3D_RGB, GPU_TEXTURE0, GPU_PREVIOUS, GPU_PRIMARY_COLOR);
	wrong += tev_three_outside(&e);
	C3D_TexEnvSrc(&e, C3D_RGB, GPU_CONSTANT, GPU_TEXTURE1, GPU_PRIMARY_COLOR);
	wrong += tev_three_outside(&e);
	if (wrong) {
		printf("%d stages judged wrongly\n", wrong);
	}
	return wrong != 0;
}
