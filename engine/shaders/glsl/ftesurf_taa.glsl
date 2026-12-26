!!ver 130-450
!!samps scene=0 depth=1 history=2
!!cvarf r_taa_sharpen=0
!!cvarf r_taa_clip=1.25
!!cvarf r_taa_debug=0
// FTESurf Patch 2183: temporal anti-aliasing (r_taa). The camera is jittered by a sub-pixel
// offset each frame; this pass blends the new frame into the previous output (the history),
// found by reprojecting each pixel's depth with last frame's camera, after clipping the history
// to the colours around the pixel in this frame so moved or uncovered things do not smear.
// Lines starting with // are copied as C comments by generatebuiltinsl: keep comments that way.

varying vec2 tc;

#ifdef VERTEX_SHADER
attribute vec2 v_texcoord;
void main ()
{
	tc = vec2(v_texcoord.x, 1.0 - v_texcoord.y);
	gl_Position = ftetransform();
}
#endif

#ifdef FRAGMENT_SHADER
uniform mat4 m_taareproj;	// this frame's unjittered clip space to last frame's
uniform mat4 m_taareprojfar;	// the same for a point infinitely far away (the turn alone)
uniform vec4 e_taaparams;	// x weight of the new frame (1 = no history), y viewmodel depth limit, z depth beyond
						// which the far answer is tried, w pixels of motion a frame that drop the history (0: never)
uniform vec2 e_sourcesize;
uniform float cvar_r_taa_sharpen;
uniform float cvar_r_taa_clip;
uniform float cvar_r_taa_debug;
#ifdef TAA_SPLIT
uniform float e_time;
// The frame goes out in the scene's own format and the history into a target of its own, 10 bits a channel holding the
// square root of the colour (TAA_HDR: of the colour over one plus its brightest channel, so values above 1 fit).
vec3 packhistory(vec3 c)
{
#ifdef TAA_HDR
	c /= 1.0 + max(c.r, max(c.g, c.b));
#endif
	return sqrt(c);
}
vec3 readhistory(vec2 uv)
{
	vec3 c = texture2D(s_history, uv).rgb;
	c *= c;
#ifdef TAA_HDR
	c /= max(1.0 - max(c.r, max(c.g, c.b)), 1.0 / 1024.0);
#endif
	return c;
}
#else
#define readhistory(uv) texture2D(s_history, uv).rgb
#endif

vec3 toycocg(vec3 c)
{
	return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}
vec3 fromycocg(vec3 c)
{
	return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Catmull-Rom history in five bilinear taps: the history is resampled every frame, and at a few
// hundred frames a second a bilinear read would blur it a little more each time.
vec3 historyat(vec2 uv)
{
	vec2 pos = uv * e_sourcesize;
	vec2 c1 = floor(pos - 0.5) + 0.5;
	vec2 f = pos - c1;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	vec2 w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2;
	vec2 t0 = (c1 - 1.0) / e_sourcesize;
	vec2 t3 = (c1 + 2.0) / e_sourcesize;
	vec2 t12 = (c1 + w2 / w12) / e_sourcesize;
	vec3 r = readhistory(vec2(t12.x, t0.y)) * (w12.x * w0.y) +
		readhistory(vec2(t0.x, t12.y)) * (w0.x * w12.y) +
		readhistory(t12) * (w12.x * w12.y) +
		readhistory(vec2(t3.x, t12.y)) * (w3.x * w12.y) +
		readhistory(vec2(t12.x, t3.y)) * (w12.x * w3.y);
	float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
	return max(r / w, vec3(0.0));
}

void main ()
{
	vec2 texel = 1.0 / e_sourcesize;
	vec3 cur = texture2D(s_scene, tc).rgb;

	// this frame's colours around the pixel: mean and spread (variance clipping), and the
	// nearest depth among them, so an edge reprojects with the thing in front
	vec3 m1 = vec3(0.0), m2 = vec3(0.0);
	float d = 1.0;
	for (int y = -1; y <= 1; y++)
	for (int x = -1; x <= 1; x++)
	{
		vec2 o = vec2(float(x), float(y)) * texel;
		vec3 c = toycocg(texture2D(s_scene, tc + o).rgb);
		m1 += c;
		m2 += c * c;
		d = min(d, texture2D(s_depth, tc + o).r);
	}
	m1 *= 1.0 / 9.0;
	m2 *= 1.0 / 9.0;
	vec3 sigma = sqrt(max(m2 - m1 * m1, vec3(0.0)));
	vec3 lo = m1 - cvar_r_taa_clip * sigma;
	vec3 hi = m1 + cvar_r_taa_clip * sigma;

	vec2 prevtc;
	float a = e_taaparams.x;
	vec3 yc = toycocg(cur);
	if (d < e_taaparams.y)
	{	// the viewmodel moves with the camera: assume it stayed where it is on screen, but its bob and sway are not
		// in any camera, so it keeps less history
		prevtc = tc;
		a = max(a, 0.3);
	}
	else
	{
		vec4 clip = vec4(tc * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
		vec4 prev = m_taareproj * clip;
		vec4 far = m_taareprojfar * clip;
		vec2 pn = (prev.xy / max(prev.w, 1e-6)) * 0.5 + 0.5;
		vec2 pf = (far.xy / max(far.w, 1e-6)) * 0.5 + 0.5;
		// the 3D sky and the skybox sit on sky surfaces much nearer than what they show, so their depth moves them
		// wrongly: try both answers and keep the history that looks like this pixel now
		prevtc = pn;
		if (prev.w <= 0.0)
			a = 1.0;
		else if (d > e_taaparams.z && far.w > 0.0)
		{	// only for distant pixels: on near textured ground a chance colour match would pick the wrong one
			float en = length(toycocg(readhistory(pn)) - yc);
			float ef = length(toycocg(readhistory(pf)) - yc);
			if (ef < en)
				prevtc = pf;
		}
		// fast motion: the history comes from far away and is resampled every frame, so it fades out with the
		// motion (full from 1 pixel a frame, none at w); a surfer's view is mostly fast, and MSAA keeps the edges
		if (e_taaparams.w > 1.0)
			a = max(a, clamp((length((prevtc - tc) * e_sourcesize) - 1.0) / (e_taaparams.w - 1.0), 0.0, 1.0));
	}
	if (prevtc.x < 0.0 || prevtc.y < 0.0 || prevtc.x > 1.0 || prevtc.y > 1.0)
		a = 1.0;	// it was off screen last frame

	vec3 res = cur;
	if (a < 1.0)
	{	// a reset frame never reads the history (a new target holds no colours yet)
		vec3 h = clamp(toycocg(historyat(prevtc)), lo, hi);
		// luminance weights keep a bright pixel from flickering through the blend
		float wc = a / (1.0 + yc.x);
		float wh = (1.0 - a) / (1.0 + h.x);
		res = fromycocg((yc * wc + h * wh) / max(wc + wh, 1e-6));
	}

	// optional: give back some of the softness the blend takes
	res += (cur - fromycocg(m1)) * cvar_r_taa_sharpen;
	res = max(res, vec3(0.0));
	gl_FragColor = vec4(res, 1.0);
#ifdef TAA_HDR
// the target holds 6, 6 and 5 bits of a colour's fraction, and drivers may cut the rest off instead of rounding (they do):
// the picture lost a little light to it. Rounded here, a stored value is what was meant on every driver
	highp uvec3 bits = floatBitsToUint(res) + uvec3(0x10000u, 0x10000u, 0x20000u);
	gl_FragColor.rgb = uintBitsToFloat(bits & uvec3(0xfffe0000u, 0xfffe0000u, 0xfffc0000u));
#endif
#ifdef TAA_SPLIT
// rounded up or down by chance, another way each frame: rounded to the nearest, a small weight of the new frame never
// moved the history the last few steps
	float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy + 5.588238 * floor(fract(e_time) * 61.0), vec2(0.06711056, 0.00583715))));
	fte_fragdata1 = vec4(packhistory(res) + (dither - 0.5) / 1023.0, 1.0);
#endif
	if (cvar_r_taa_debug > 0.0)
	{	// diagnostic: 1 = how far the reprojected history is from this frame (x8); 2 = the motion in pixels (r/g, /8)
		if (cvar_r_taa_debug < 1.5)
			gl_FragColor.rgb = abs(readhistory(prevtc) - cur) * 8.0;
		else
			gl_FragColor.rgb = vec3(abs(prevtc - tc) * e_sourcesize / 8.0, 0.0);
	}
}
#endif
