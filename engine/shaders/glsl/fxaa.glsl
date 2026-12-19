!!samps 1
!!cvarf shadows=0
!!cvarf r_dither=0
#include "sys/defs.h"
//
//This shader implements super-sampled anti-aliasing.
//

varying vec2 texcoord;
#ifdef GAMMA
//FTESurf: the scene gamma (defaultgammacb.glsl) on each tap, in this pass: r_fxaa straight after it on a tile based gpu
//(gl_rmain.c scenepp_antialias_gamma), a full screen pass less
varying mediump vec4 vc;	//gamma, contrast, brightness, contrastboost
uniform float cvar_r_dither;
varying mediump float vchanged;	//defaultgammacb.glsl's: whether the gamma changes anything whatever the pixel
#endif

#ifdef VERTEX_SHADER
void main()
{
	texcoord = v_texcoord.xy;
	texcoord.y = 1.0 - texcoord.y;
#ifdef GAMMA
	vc = v_colour;
	vchanged = (v_colour.r != 1.0 || v_colour.g != 1.0 || v_colour.b != 0.0 || v_colour.a != 1.0 || cvar_r_dither > 0.0) ? 1.0 : 0.0;
#endif
	gl_Position = ftetransform();
}
#endif
#ifdef FRAGMENT_SHADER
uniform vec2 e_sourcesize;
#ifdef GAMMA
uniform mediump float cvar_shadows;
//defaultgammacb.glsl's maths, in mediump as there (its epsilons above mediump's smallest normal number)
mediump float gammalift(mediump vec3 t, mediump float y)
{
	mediump float lift = 0.14 * clamp(cvar_shadows, 0.0, 1.0) *
		smoothstep(2.0/255.0, 0.04, y) * (1.0 - smoothstep(0.04, 0.65, y));
	mediump float peak = max(max(t.r, t.g), t.b);
	return min(lift, y * max(0.0, 1.0/max(peak, 1.0/1024.0) - 1.0));
}
mediump vec3 gammaof(mediump vec3 t)
{
	mediump float y = max(dot(t, vec3(0.2126, 0.7152, 0.0722)), 0.0);
	t *= 1.0 + gammalift(t, y)/max(y, 1.0/1024.0);
	t = vc.a * t/((vc.a-1.0)*t + 1.0);
	vec3 tp = max(t, vec3(0.0));
	return pow(tp, vec3(vc.r))*vc.g + vc.b;
}
vec3 gammadither(mediump vec3 t)
{	//the noise the gamma pass adds to its pixel's colour (here the centre tap's)
	mediump float y = max(dot(t, vec3(0.2126, 0.7152, 0.0722)), 0.0);
	mediump float lift = gammalift(t, y);
	float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
	mediump float changed = (lift > 0.0 || vchanged > 0.5) ? 1.0 : 0.0;
	mediump float toe = smoothstep(2.0/255.0, 0.04, y);
	return vec3(noise * changed * toe / 255.0);
}
#define TAP(c) gammaof(texture2D(s_t0, c).rgb)
#else
#define TAP(c) texture2D(s_t0, c).xyz
#endif

void main( void )
{
	const mediump float FXAA_SPAN_MAX = 8.0;
	const mediump float FXAA_REDUCE_MUL = 1.0/8.0;
	const mediump float FXAA_REDUCE_MIN = 1.0/128.0;

	mediump vec3 rgbNW=TAP(texcoord+(vec2(-1.0,-1.0)/e_sourcesize));
	mediump vec3 rgbNE=TAP(texcoord+(vec2(1.0,-1.0)/e_sourcesize));
	mediump vec3 rgbSW=TAP(texcoord+(vec2(-1.0,1.0)/e_sourcesize));
	mediump vec3 rgbSE=TAP(texcoord+(vec2(1.0,1.0)/e_sourcesize));
	mediump vec3 rgbM=TAP(texcoord);

	mediump vec3 luma=vec3(0.299, 0.587, 0.114);
	mediump float lumaNW = dot(rgbNW, luma);
	mediump float lumaNE = dot(rgbNE, luma);
	mediump float lumaSW = dot(rgbSW, luma);
	mediump float lumaSE = dot(rgbSE, luma);
	mediump float lumaM  = dot(rgbM,  luma);

	mediump float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
	mediump float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

	mediump vec2 dir;
	dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
	dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

	mediump float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * FXAA_REDUCE_MUL), FXAA_REDUCE_MIN);

	mediump float rcpDirMin = 1.0/(min(abs(dir.x), abs(dir.y)) + dirReduce);

	dir = min(vec2( FXAA_SPAN_MAX,  FXAA_SPAN_MAX),
	max(vec2(-FXAA_SPAN_MAX, -FXAA_SPAN_MAX),
	dir * rcpDirMin)) / e_sourcesize;

	mediump vec3 rgbA = (1.0/2.0) * (TAP(texcoord.xy + dir * (1.0/3.0 - 0.5)) + TAP(texcoord.xy + dir * (2.0/3.0 - 0.5)));
	mediump vec3 rgbB = rgbA * (1.0/2.0) + (1.0/4.0) * (TAP(texcoord.xy + dir * (0.0/3.0 - 0.5)) + TAP(texcoord.xy + dir * (3.0/3.0 - 0.5)));
	mediump float lumaB = dot(rgbB, luma);

	if((lumaB < lumaMin) || (lumaB > lumaMax))
		gl_FragColor.xyz=rgbA;
	else
		gl_FragColor.xyz=rgbB;
	gl_FragColor.a = 1.0;
#ifdef GAMMA
	gl_FragColor.xyz += gammadither(texture2D(s_t0, texcoord).rgb);
#endif
}
#endif
