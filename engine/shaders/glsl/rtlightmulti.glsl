!!ver 100 300
!!permu BUMP
!!permu FOG
!!cvardf r_glsl_pcf
!!samps diffuse normalmap specular shadowmap

#include "sys/defs.h"

//FTESurf: up to ML_MAX realtime lights in one draw of a batch of world faces (gl_shadow.c Sh_MultiLightFlush): each light's
//values in the l_ml_* arrays (gl_backend.c GLBE_MultiLightCapture, the ones its own rtlight.glsl draw would have), its map a
//region of the shadow atlas (Sh_PrepareShadowMaps). rtlight.glsl's sum, light by light, in one pass over the faces instead of
//a pass a light.

#define ML_MAX 8

varying vec2 tcbase;
varying vec3 wpos;
varying mediump vec3 wn, ws, wt;	//unit vectors: mediump, half their varying memory on a tile gpu
#if defined(SPECULAR)
varying vec3 eyevector;
#endif

#ifdef VERTEX_SHADER
#include "sys/skeletal.h"
void main ()
{
	vec3 n, s, t, w;
	gl_Position = skeletaltransform_wnst(w,n,s,t);
	tcbase = v_texcoord;
	wpos = w;
	n = normalize(n);
	s = normalize(s);
	t = normalize(t);
	wn = n;
	ws = s;
	wt = t;
#if defined(SPECULAR)
	vec3 eyeminusvertex = e_eyepos - w.xyz;
	eyevector = vec3(dot(eyeminusvertex, s), dot(eyeminusvertex, t), dot(eyeminusvertex, n));	//(the highp vectors)
#endif
}
#endif

#ifdef FRAGMENT_SHADER
#include "sys/fog.h"
uniform int l_ml_count;
uniform vec4 l_ml_pos[ML_MAX];		//origin, radius
uniform vec4 l_ml_col[ML_MAX];		//colour, linear falloff (l_lightlinear)
uniform vec4 l_ml_scale[ML_MAX];	//l_lightcolourscale; w: 0 no map, 1 point light's map, 2 spot light's map, 3 spot light without
uniform mat4 l_ml_cube[ML_MAX];		//l_cubematrix (world space)
uniform vec4 l_ml_smproj[ML_MAX];	//l_shadowmapproj
uniform vec4 l_ml_atlas[ML_MAX];	//l_shadowmapatlas

//sys/pcf.h's ShadowmapCoord and ShadowmapFilter with the light's own projection and atlas region
vec3 mlcoord(int i, vec4 cubeproj, bool spot)
{
	vec3 c;
	if (spot)
		c = ((cubeproj.yxz-vec3(0.0,0.0,0.015))/cubeproj.w + vec3(1.0, 1.0, 1.0)) * vec3(0.5, 0.5, 0.5);
	else
	{
		vec3 dir = abs(cubeproj.xyz);
		vec3 t = cubeproj.xyz;
		float ma = dir.z;
		vec3 axis = vec3(0.5/3.0, 0.5/2.0, 0.5);
		if (dir.x > ma)
		{
			ma = dir.x;
			t = cubeproj.zyx;
			axis.x = 0.5;
		}
		if (dir.y > ma)
		{
			ma = dir.y;
			t = cubeproj.xzy;
			axis.x = 2.5/3.0;
		}
		if (t.z > 0.0)
		{
			axis.y = 1.5/2.0;
			t.z = -t.z;
		}
		c = axis + ((l_ml_smproj[i].xyz*t.xyz + vec3(0.0, 0.0, l_ml_smproj[i].w)) / -t.z);
	}
	return vec3(l_ml_atlas[i].xy + c.xy*l_ml_atlas[i].zw, c.z);
}
#ifndef r_glsl_pcf
#define r_glsl_pcf 9
#endif
#if r_glsl_pcf < 1
#undef r_glsl_pcf
#define r_glsl_pcf 9
#endif
#ifdef USE_ARB_SHADOW
#define mlsamp(x,y) float(shadow2D(s_shadowmap, sc + (vec3(x,y,0.0)*l_shadowmapscale.xyx)))
#else
#define mlsamp(x,y) float(texture2D(s_shadowmap, sc.xy + (vec2(x,y)*l_shadowmapscale.xy)).r >= sc.z)
#endif
float mlshadow(int i, vec4 cubeproj, bool spot)
{
	vec3 sc = mlcoord(i, cubeproj, spot);
	float s = 0.0;
#if r_glsl_pcf >= 1 && r_glsl_pcf < 5
	s += mlsamp(0.0, 0.0);
#elif r_glsl_pcf >= 5 && r_glsl_pcf < 9
	s += mlsamp(-1.0, 0.0);
	s += mlsamp(0.0, -1.0);
	s += mlsamp(0.0, 0.0);
	s += mlsamp(0.0, 1.0);
	s += mlsamp(1.0, 0.0);
	s/=5.0;
#elif defined(USE_ARB_SHADOW)
	//sys/pcf.h's ShadowPCF9: the nine bilinear compares' sum from four (tile gpus)
	vec2 p = sc.xy / l_shadowmapscale.xy - vec2(0.5);
	vec2 fl = floor(p), f = p - fl;
	vec2 wa = vec2(2.0) - f, wb = vec2(1.0) + f;
	vec2 a = (fl - vec2(0.5) + vec2(1.0) / wa) * l_shadowmapscale.xy;
	vec2 b = (fl + vec2(1.5) + f / wb) * l_shadowmapscale.xy;
	s = ((float(shadow2D(s_shadowmap, vec3(a.x, a.y, sc.z))) * wa.x + float(shadow2D(s_shadowmap, vec3(b.x, a.y, sc.z))) * wb.x) * wa.y
		+ (float(shadow2D(s_shadowmap, vec3(a.x, b.y, sc.z))) * wa.x + float(shadow2D(s_shadowmap, vec3(b.x, b.y, sc.z))) * wb.x) * wb.y) / 9.0;
#else
	s += mlsamp(-1.0, -1.0);
	s += mlsamp(-1.0, 0.0);
	s += mlsamp(-1.0, 1.0);
	s += mlsamp(0.0, -1.0);
	s += mlsamp(0.0, 0.0);
	s += mlsamp(0.0, 1.0);
	s += mlsamp(1.0, -1.0);
	s += mlsamp(1.0, 0.0);
	s += mlsamp(1.0, 1.0);
	s/=9.0;
#endif
	return s;
}

void main ()
{
	//tile gpus: colours, normals and directions in mediump; the lights' offsets, reaches and the coordinates as they were
	mediump vec4 bases = texture2D(s_diffuse, tcbase);
#if defined(BUMP) || defined(SPECULAR)
	mediump vec3 bumps = normalize(vec3(texture2D(s_normalmap, tcbase)) - 0.5);
#endif
#ifdef SPECULAR
	mediump vec4 specs = texture2D(s_specular, tcbase);
	mediump vec3 eyedir = normalize(eyevector);	//once, not a light
#endif
	mediump vec3 total = vec3(0.0);
	for (int i = 0; i < ML_MAX; i++)
	{
		if (i >= l_ml_count)
			break;
		vec3 lm = l_ml_pos[i].xyz - wpos;
		float r = l_ml_pos[i].w;
		float d2 = dot(lm, lm);
		float colorscale = max(1.0 - d2/(r*r), 0.0);
		if (l_ml_col[i].w > 0.0)	//the Quake II rerelease's shadow lights (LFLAG_LINEARFALLOFF)
			colorscale = max(r - sqrt(d2), 0.0) / (r + l_ml_col[i].w);
		if (colorscale <= 0.0)
			continue;	//beyond its reach: no taps, no light
		float kind = l_ml_scale[i].w;
		vec4 cubeproj = l_ml_cube[i] * vec4(wpos, 1.0);
		if (kind > 1.5)
		{	//a spot light: nothing behind it, the cone's falloff
			float spotfront = step(0.0, cubeproj.w);
			vec2 spot = ((cubeproj.st)/max(abs(cubeproj.w), 0.000001));
			colorscale *= spotfront * max(1.0-(dot(spot,spot)), 0.0);
			if (colorscale <= 0.0)
				continue;
		}
		if (kind > 0.5 && kind < 2.5)
		{
			colorscale *= mlshadow(i, cubeproj, kind > 1.5);
			if (colorscale <= 0.0)
				continue;
		}
		vec3 lightvector = vec3(dot(lm, ws), dot(lm, wt), dot(lm, wn));
		mediump vec3 nl = normalize(lightvector);
		mediump vec4 sc = l_ml_scale[i];
#ifdef BUMP
		mediump vec3 diff = bases.rgb * (sc.x + sc.y * max(dot(bumps, nl), 0.0));
#else
		mediump vec3 diff = bases.rgb * (sc.x + sc.y * max(nl.z, 0.0));
#endif
#ifdef SPECULAR
		mediump vec3 halfdir = normalize(eyedir + nl);
		float specdot = max(dot(halfdir, bumps), 0.0);	//(the power's argument in highp)
		mediump float spec = pow(specdot, FTE_SPECULAR_EXPONENT * specs.a)*float(SPECMUL);
		diff += sc.z * spec * specs.rgb;
#endif
		mediump float lightfrac = colorscale;
		mediump vec3 lightcol = l_ml_col[i].rgb;
		total += diff * lightfrac * lightcol;
	}
	gl_FragColor = vec4(fog3additive(total), 1.0);
}
#endif
