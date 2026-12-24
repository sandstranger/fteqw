// The engine's own SSE2 paths (the skinning of pose_rigid.h, the collision walk of com_bih.c, the light cull of
// gl_backend.c): x86's intrinsics, or on Android's arm64 the same ones on NEON through the app's sse2neon (its
// third_party/sse2neon is on the include path of every engine: the app's root CMakeLists.txt). The Vulkan backend's
// own (vk_backend.c) are left as upstream has them: Android builds without it (bothdefs.h).
// One place decides it; a path asks for FTE_SSE2 and writes the intrinsics once.
//	FTE_SSE2: the intrinsics are there.
//	FTE_SSE2_NEON: they are sse2neon's. Its multiplies and adds stay separate instructions as SSE2's do, so a path
//		gives x86's values bit for bit, while the scalar loops beside them are built with fused multiply-adds on arm64
//		and differ from both in the last bits.
#ifndef FTE_SSE2_H
#define FTE_SSE2_H
#if defined(__SSE2__) || defined(_M_X64)
	#include <emmintrin.h>
	#define FTE_SSE2
#elif defined(ANDROID) && defined(__aarch64__) && !defined(FTE_TARGET_WEB)
	// _mm_min_ps / _mm_max_ps return the second operand on ties and unordered inputs, as SSE's (NEON's own min and max
	// do not): com_bih.c counts on it.
	#ifndef SSE2NEON_PRECISE_MINMAX
		#define SSE2NEON_PRECISE_MINMAX 1
	#endif
	#include "sse2neon.h"
	#define FTE_SSE2
	#define FTE_SSE2_NEON
#endif
#endif
