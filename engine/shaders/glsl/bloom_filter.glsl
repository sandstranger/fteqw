!!cvarv r_bloom_filter
!!cvardf r_bloom_luma=1
!!samps 1
//the bloom filter
//filter out any texels which are not to bloom

varying vec2 tc;

#ifdef VERTEX_SHADER
attribute vec2 v_texcoord;
void main ()
{
	tc = v_texcoord;
	gl_Position = ftetransform();
}
#endif
#ifdef FRAGMENT_SHADER
uniform vec3 cvar_r_bloom_filter;
#ifdef HALFSIZE
uniform vec3 e_glowmod;
#endif
//tile gpus: the colours in mediump; the brightness's scale factor in highp (its divisor goes below mediump's smallest normal
//number on dark pixels, where 0/0 would be a NaN)
mediump vec3 bloompart(mediump vec3 c)
{
#if r_bloom_luma
	//FTESurf Patch 1912: by brightness, keeping the hue: a per-channel cut kept a warm grey sky's red and green and
	//dropped its blue, so bloom glowed yellow round a white sun (bhop_canals save 49)
	float t = dot(cvar_r_bloom_filter, vec3(1.0/3.0));
	float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
	mediump float k = max(l - t, 0.0) / ((1.0 - t) * max(l, 0.0001));
	return c * k;
#else
	return max(c - cvar_r_bloom_filter, vec3(0.0))/(1.0-cvar_r_bloom_filter);
#endif
}
#define TAP(x, y) bloompart(texture2D(s_t0, tc + e_glowmod.st * vec2(x, y)).rgb)
void main ()
{
#ifdef HALFSIZE
//tile gpus: the filter, the blur of its full size image and the first smaller level's, straight into that level
	gl_FragColor.rgb =
		0.140625 * TAP(0.0, 0.0) +
		0.1171875 * (TAP(-1.0, 0.0) + TAP(1.0, 0.0) + TAP(0.0, -1.0) + TAP(0.0, 1.0)) +
		0.09765625 * (TAP(-1.0, -1.0) + TAP(1.0, -1.0) + TAP(-1.0, 1.0) + TAP(1.0, 1.0));
#else
	gl_FragColor.rgb = bloompart(texture2D(s_t0, tc).rgb);
#endif
}
#endif
