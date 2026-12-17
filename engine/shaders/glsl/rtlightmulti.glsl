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
varying vec3 wn, ws, wt;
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
	wn = normalize(n);
	ws = normalize(s);
	wt = normalize(t);
#if defined(SPECULAR)
	vec3 eyeminusvertex = e_eyepos - w.xyz;
	eyevector = vec3(dot(eyeminusvertex, ws), dot(eyeminusvertex, wt), dot(eyeminusvertex, wn));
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
	vec4 bases = texture2D(s_diffuse, tcbase);
#if defined(BUMP) || defined(SPECULAR)
	vec3 bumps = normalize(vec3(texture2D(s_normalmap, tcbase)) - 0.5);
#endif
#ifdef SPECULAR
	vec4 specs = texture2D(s_specular, tcbase);
#endif
	vec3 total = vec3(0.0);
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
		vec3 nl = normalize(lightvector);
#ifdef BUMP
		vec3 diff = bases.rgb * (l_ml_scale[i].x + l_ml_scale[i].y * max(dot(bumps, nl), 0.0));
#else
		vec3 diff = bases.rgb * (l_ml_scale[i].x + l_ml_scale[i].y * max(nl.z, 0.0));
#endif
#ifdef SPECULAR
		vec3 halfdir = normalize(normalize(eyevector) + nl);
		float spec = pow(max(dot(halfdir, bumps), 0.0), FTE_SPECULAR_EXPONENT * specs.a)*float(SPECMUL);
		diff += l_ml_scale[i].z * spec * specs.rgb;
#endif
		total += diff * colorscale * l_ml_col[i].rgb;
	}
	gl_FragColor = vec4(fog3additive(total), 1.0);
}
#endif
