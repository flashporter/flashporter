/* BUFFERS OF STAGE3D IN VIDEO MEMORY, where the GPU reads corners and indices faster than in main memory. Only with
   PORT_CFLAGS=-DPORT_S3D_VRAM_MESHES=1536 (KB at most): what it gains is not measured. Included by stage3d_pica.inc.

   A buffer that the game has not changed for a second is copied by the GPU's queue, a few in each frame, before the frame's first
   draw. The one in main memory stays: it is the source, the processor reads it, and it is used again as soon as the copy is not valid.
   The plan is CitroGX's (EstebanPdN, MIT: src/video.cpp; its limits too: 256 KB and 12 copies a picture, 60 pictures without use).

   Textures, surfaces and targets come first: copies are made only while S3D_MESH_LEFT stays free, and go when it does not. */

#define S3D_MESH_LEFT (1024u * 1024u)
#define S3D_MESH_FRAME (256u * 1024u) /* in one picture; a larger one goes alone */
enum { S3D_MESHES = 96, S3D_MESH_LOADS = 4 /* citro3d's queue has room for 32 jobs */, S3D_MESH_IDLE = 60 };

static struct {
	const void *from; /* NULL: a free place */
	void *to;
	uint32_t stamp, bytes, goneAt; /* stamp: of the buffer when it was copied. goneAt: not used any more since, the GPU may still read it */
	int16_t buffer;
	bool gone;
} s3dMesh[S3D_MESHES];
static uint32_t s3dMeshBytes;

static bool s3d_mesh_valid(int i)
{
	const S3DBuf *b = &s3dBufs[s3dMesh[i].buffer];
	return !s3dMesh[i].gone && b->used && b->curBuf == 0 && b->data == s3dMesh[i].from && b->stamp == s3dMesh[i].stamp;
}

/* where the GPU reads a buffer */
static const void *s3d_mesh_at(const void *from)
{
	for (int i = 0; i < S3D_MESHES && from != NULL; i++) {
		if (s3dMesh[i].from == from && s3d_mesh_valid(i)) {
			return s3dMesh[i].to;
		}
	}
	return from;
}

static bool s3d_mesh_copied(int buffer)
{
	for (int i = 0; i < S3D_MESHES; i++) {
		if (s3dMesh[i].from != NULL && s3dMesh[i].buffer == buffer && s3d_mesh_valid(i)) {
			return true;
		}
	}
	return false;
}

/* (not Gpu3ds_vramRoom: that one sends other pictures out) */
static bool s3d_mesh_room(uint32_t bytes)
{
	void *probe = vramAlloc(bytes);
	if (probe != NULL) {
		vramFree(probe);
	}
	return probe != NULL;
}

/* in the GPU's frame, before its first draw */
static void s3d_mesh_frame(void)
{
	const bool tight = !s3d_mesh_room(S3D_MESH_LEFT);
	int place = -1;
	for (int i = 0; i < S3D_MESHES; i++) {
		if (s3dMesh[i].from != NULL && !s3dMesh[i].gone &&
			(tight || !s3d_mesh_valid(i) || renderFrame - s3dBufs[s3dMesh[i].buffer].lastFrame > S3D_MESH_IDLE)) {
			s3dMesh[i].gone = true;
			s3dMesh[i].goneAt = renderFrame;
		}
		if (s3dMesh[i].gone && renderFrame - s3dMesh[i].goneAt >= 2) {
			vramFree(s3dMesh[i].to);
			s3dMeshBytes -= s3dMesh[i].bytes;
			memset(&s3dMesh[i], 0, sizeof s3dMesh[i]);
		}
	}
	uint32_t sent = 0;
	for (int k = 0, loads = 0; k < S3D_MAX_BUFS && !tight && loads < S3D_MESH_LOADS; k++) {
		const S3DBuf *b = &s3dBufs[k];
		const uint32_t bytes = ((uint32_t)b->bytes + 15u) & ~15u;
		if (!b->used || b->curBuf != 0 || b->bytes < 64 || renderFrame - b->lastFrame > 1 || renderFrame - b->filledAt < S3D_MESH_IDLE ||
			(sent > 0 && sent + bytes > S3D_MESH_FRAME) || s3dMeshBytes + bytes > (PORT_S3D_VRAM_MESHES) * 1024u || s3d_mesh_copied(k)) {
			continue;
		}
		for (place = 0; place < S3D_MESHES && s3dMesh[place].from != NULL; place++) {
		}
		void *to = place < S3D_MESHES && s3d_mesh_room(bytes + S3D_MESH_LEFT) ? vramAlloc(bytes) : NULL;
		if (to == NULL) {
			break;
		}
		GX_RequestDma((u32 *)b->data, (u32 *)to, bytes); /* (into citro3d's queue: it runs at the frame's end, before the draws) */
		splits++;
		loads++;
		sent += bytes;
		s3dMeshBytes += bytes;
		s3dMesh[place].from = b->data, s3dMesh[place].to = to, s3dMesh[place].stamp = b->stamp, s3dMesh[place].bytes = bytes;
		s3dMesh[place].buffer = (int16_t)k;
		static bool noted;
		if (!noted) {
			noted = true;
			pica_note("Stage3D PICA: buffers that stay the same go into video memory (at most %u KB)", (unsigned)(PORT_S3D_VRAM_MESHES));
		}
	}
}
