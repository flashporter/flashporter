/* ---- where the player's CPU time goes (runtime.log, Gpu3ds_profReport) ----
   Each moment of Gpu3ds_render is charged to one slot of the eye being played (exclusive: a target switch
   inside an image counts as the switch, not as the image). For deciding what to make faster, e.g. what
   the right eye's second play costs (KingdomGen with 3D: 6.7 ms of CPU a frame, 2026-11-28). */
enum { PROF_OTHER, PROF_BEGIN, PROF_RESTART, PROF_UPLOAD, PROF_FILL, PROF_IMAGE, PROF_REFLECT, PROF_SURFACE,
	PROF_MATRIX, PROF_MOSAIC, PROF_BOTTOM, PROF_STRIPS, PROF_N };
static const char *const profName[PROF_N] = {"other", "switch", "restart", "upload", "fill", "image", "reflect",
	"surface", "matrix", "mosaic", "lower", "strips"}; /* strips: images with strips (DisplacementMapFilter), wherever drawn */
static u64 prof[2][PROF_N];
static uint32_t profCmds[2][PROF_N], profQuads[2], profFrames, profTimedFrames;
static int profEye, profSlot;
static u64 profT;
static bool profOn; /* only inside Gpu3ds_render (begin and uploads happen while presenting too) */
bool Gpu3ds_profiling;
/* from now on charge `slot`; returns the slot charged until now (to go back to) */
static int prof_to(int slot)
{
	if (!profOn) {
		return profSlot;
	}
	u64 n = svcGetSystemTick();
	prof[profEye][profSlot] += n - profT;
	profT = n;
	int was = profSlot;
	profSlot = slot;
	return was;
}

void Gpu3ds_profReport(char *out, size_t size)
{
	size_t len = 0;
	double f = profFrames > 0 ? (double)profFrames : 1;
	/* Commands are counted throughout the window. Normal play times only its last 60 frames. */
	double timed = profTimedFrames ? (double)profTimedFrames : 1;
	for (int e = 0; e < 2 && len < size; e++) {
		double sum = 0;
		for (int s = 0; s < PROF_N; s++)
			sum += prof[e][s];
		len += snprintf(out + len, size - len, "%s%s eye %.2f ms (%.0f quads):", e ? "\n   " : "", e ? "right" : "left",
			sum / CPU_TICKS_PER_MSEC / timed, profQuads[e] / f);
		for (int s = 0; s < PROF_N && len < size; s++)
			if (prof[e][s] > 0) {
				len += snprintf(out + len, size - len, " %s %.2f/%.0f", profName[s], prof[e][s] / CPU_TICKS_PER_MSEC / timed,
					profCmds[e][s] / f);
			}
	}
	memset(prof, 0, sizeof prof);
	memset(profCmds, 0, sizeof profCmds);
	memset(profQuads, 0, sizeof profQuads);
	if (len < size) {
		snprintf(out + len, size - len, " (timed %u/%u frames)", (unsigned)profTimedFrames, (unsigned)profFrames);
	}
	profTimedFrames = profFrames = 0;
}

static void prof_begin(void)
{
	profT = svcGetSystemTick();
	profEye = 0, profSlot = PROF_OTHER;
	profOn = Gpu3ds_profiling;
	profFrames++;
	if (profOn) {
		profTimedFrames++;
	}
}
