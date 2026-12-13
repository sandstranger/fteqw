/*
image_astcenc.h -- ASTC textures of the OpenGL ES 3.2 renderer (Android: FTE_ASTC).

The 2D RGBA8 textures the loader makes from files and from the game's own data (Image_LoadTextureFromMemory,
Image_LoadRawTexture) are compressed to ASTC LDR by the app's astc-encoder (astcencsources/AstcTextures) on the loader
threads, kept in a RAM cache and on disk (astc_texture_cache.h), and uploaded as PTI_ASTC_*. The OpenGL ES 2.0 renderer
(the launcher's legacy mode) and the other renderers upload them as before; so do runtime textures (Image_Upload:
lightmaps, fonts, video),
render targets, paletted, cube and 3D textures, and the engine's lookup tables ($colourmap and the like).

Footprints: the interface and normal maps 4x4, the world's opaque textures the launcher's block size (the
environment, AstcTextures.h); anything with transparency 4x4 with its alpha checked (level 0 at most 16 of 255 off, the
mip levels' soft alpha 32, and on every level a fully transparent texel decodes below 17; else it stays uncompressed,
recorded so).
The cache's folder and switch come from the launcher (setTextureCacheData, JNA).
*/
#ifndef IMAGE_ASTCENC_H
#define IMAGE_ASTCENC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FTEASTC_WORLD	0	/*the launcher's block size when opaque*/
#define FTEASTC_DETAIL	1	/*the interface, normal maps: 4x4*/

/*the largest alpha error the textures with transparency may come out with, of 255: level 0, and the mip levels (box
filtered, their alpha soft at every edge); a fully transparent texel decodes below FTEASTC_ALPHA_FLOOR, so an alpha test
"above 0" tests above 16.5 / 255 on the ASTC path and keeps the transparent texels out*/
#define FTEASTC_MAX_ALPHA_ERROR		16
#define FTEASTC_MIP_ALPHA_ERROR		32
#define FTEASTC_ALPHA_FLOOR			17

typedef struct
{
	const void *data;	/*rows packed, 4 bytes a texel*/
	unsigned int width;
	unsigned int height;
} fteastc_level_t;

/*one line for the console: the encoder's settings*/
const char *FTEASTC_Describe(void);

/*the footprint of a texture of 'kind' (transparent: 4x4)*/
void FTEASTC_Footprint(int kind, int transparent, int *blockwidth, int *blockheight);

/*The levels as ASTC blockwidth x blockheight (from the caches when they have them, else compressed and cached): each
level's blocks are malloc'd into blocks[i] (sizes[i] bytes). bgra: B,G,R,A byte order; srgb: an sRGB format will
sample them; opaque: the alpha bytes mean nothing; transparent: some alpha is not 255. 0: keep them uncompressed (the
alpha did not survive, an error); nothing is allocated then.*/
int FTEASTC_Compress(const fteastc_level_t *levels, unsigned int count, int bgra, int srgb, int opaque, int transparent,
	int blockwidth, int blockheight, void **blocks, size_t *sizes);

/*the stats since the start, for the console*/
void FTEASTC_Stats(char *out, size_t outsize);

#ifdef __cplusplus
}
#endif

#endif
