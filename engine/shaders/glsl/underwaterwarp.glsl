!!cvarf r_waterwarp
!!samps screen=0 warp=1 edge=2

//this is a post processing shader that is drawn fullscreen whenever the view is underwater.
//its generally expected to warp the view a little.

varying vec2 v_stc;
varying vec2 v_warp;
varying vec2 v_edge;
#ifdef VERTEX_SHADER
attribute vec2 v_texcoord;
uniform float e_time;
void main ()
{
	gl_Position = ftetransform();
	v_stc = vec2(v_texcoord.x, 1.0-v_texcoord.y);
	v_warp.s = e_time * 0.25 + v_texcoord.s;
	v_warp.t = e_time * 0.25 + v_texcoord.t;
	v_edge = v_texcoord.xy;
}
#endif
#ifdef FRAGMENT_SHADER
uniform vec4 e_rendertexturescale;
uniform float cvar_r_waterwarp;
#ifdef FXAA
//FTESurf: r_fxaa under water on a tile based gpu: fxaa.glsl's antialias of the warped view here, its taps around the warped
//point (the warp's offset hardly changes over their few pixels), instead of a full screen pass of its own after this one
//(gl_rmain.c scenepp_waterwarp_fxaa)
uniform vec2 e_sourcesize;
mediump vec4 fxaawarp(vec2 texcoord)
{
	const mediump float FXAA_SPAN_MAX = 8.0;
	const mediump float FXAA_REDUCE_MUL = 1.0/8.0;
	const mediump float FXAA_REDUCE_MIN = 1.0/128.0;
	mediump vec3 rgbNW=texture2D(s_screen,texcoord+(vec2(-1.0,-1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbNE=texture2D(s_screen,texcoord+(vec2(1.0,-1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbSW=texture2D(s_screen,texcoord+(vec2(-1.0,1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbSE=texture2D(s_screen,texcoord+(vec2(1.0,1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbM=texture2D(s_screen,texcoord).xyz;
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
	mediump vec3 rgbA = (1.0/2.0) * (texture2D(s_screen, texcoord.xy + dir * (1.0/3.0 - 0.5)).xyz +	texture2D(s_screen, texcoord.xy + dir * (2.0/3.0 - 0.5)).xyz);
	mediump vec3 rgbB = rgbA * (1.0/2.0) + (1.0/4.0) * (texture2D(s_screen, texcoord.xy + dir * (0.0/3.0 - 0.5)).xyz + texture2D(s_screen, texcoord.xy + dir * (3.0/3.0 - 0.5)).xyz);
	mediump float lumaB = dot(rgbB, luma);
	if((lumaB < lumaMin) || (lumaB > lumaMax))
		return vec4(rgbA, 1.0);
	return vec4(rgbB, 1.0);
}
#endif
void main ()
{
	vec2 amp		= (0.010 / 0.625) * cvar_r_waterwarp * texture2D(s_edge, v_edge).rg;
	vec3 offset	= (texture2D(s_warp, v_warp).rgb - 0.5) * 2.0;
	vec2 temp		= v_stc + offset.xy * amp;
#ifdef FXAA
	gl_FragColor	= fxaawarp(temp*e_rendertexturescale.st);
#else
	gl_FragColor	= texture2D(s_screen, temp*e_rendertexturescale.st);
#endif
}
#endif
