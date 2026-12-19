!!cvarf r_bloom
!!cvarf r_bloom_mapscale=1.0
!!cvarf r_bloom_retain=1.0
!!samps 4
//add them together
//optionally apply tonemapping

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
#ifdef FXAA
//FTESurf: r_fxaa with the bloom on a tile based gpu: fxaa.glsl's antialias of the scene here, in the composite, instead of a
//full screen pass of its own before it (gl_rmain.c r_bloomfxaa)
uniform vec2 e_sourcesize;
mediump vec4 fxaabase(vec2 texcoord)
{
	const mediump float FXAA_SPAN_MAX = 8.0;
	const mediump float FXAA_REDUCE_MUL = 1.0/8.0;
	const mediump float FXAA_REDUCE_MIN = 1.0/128.0;
	mediump vec3 rgbNW=texture2D(s_t0,texcoord+(vec2(-1.0,-1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbNE=texture2D(s_t0,texcoord+(vec2(1.0,-1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbSW=texture2D(s_t0,texcoord+(vec2(-1.0,1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbSE=texture2D(s_t0,texcoord+(vec2(1.0,1.0)/e_sourcesize)).xyz;
	mediump vec3 rgbM=texture2D(s_t0,texcoord).xyz;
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
	mediump vec3 rgbA = (1.0/2.0) * (texture2D(s_t0, texcoord.xy + dir * (1.0/3.0 - 0.5)).xyz +	texture2D(s_t0, texcoord.xy + dir * (2.0/3.0 - 0.5)).xyz);
	mediump vec3 rgbB = rgbA * (1.0/2.0) + (1.0/4.0) * (texture2D(s_t0, texcoord.xy + dir * (0.0/3.0 - 0.5)).xyz + texture2D(s_t0, texcoord.xy + dir * (3.0/3.0 - 0.5)).xyz);
	mediump float lumaB = dot(rgbB, luma);
	if((lumaB < lumaMin) || (lumaB > lumaMax))
		return vec4(rgbA, 1.0);
	return vec4(rgbB, 1.0);
}
#define BLOOMBASE fxaabase(tc)
#else
#define BLOOMBASE texture2D(s_t0, tc)
#endif
uniform float cvar_r_bloom;
uniform float cvar_r_bloom_mapscale;	//FTESurf Patch 1723: the map's SetBloomScale
uniform float cvar_r_bloom_retain;
void main ()
{
	//tile gpus: the sum in mediump
	mediump float retain = cvar_r_bloom_retain;
	mediump float scale = (cvar_r_bloom == -1.0 ? 1.0 : cvar_r_bloom)*cvar_r_bloom_mapscale;
	gl_FragColor = 
		retain * BLOOMBASE +
		scale*(
			texture2D(s_t1, tc) +
			texture2D(s_t2, tc) +
			texture2D(s_t3, tc)
		) ;
}
#endif
