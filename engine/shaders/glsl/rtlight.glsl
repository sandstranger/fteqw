!!ver 100 300
!!permu TESS
!!permu BUMP
!!permu FRAMEBLEND
!!permu SKELETAL
!!permu UPPERLOWER
!!permu FOG
!!permu REFLECTCUBEMASK
!!permu INSTANCED	// FTESurf: one draw for a run of one surface lit by the light (gl_backend.c GLBE_SubmitPassInstancedRun)
!!cvarf r_glsl_offsetmapping_scale
!!cvardf r_glsl_pcf
!!cvardf r_tessellation_level=5
!!samps diffuse normalmap specular upper lower reflectcube reflectmask
!!samps =PCF shadowmap
!!samps =CUBE projectionmap

#if defined(ORM) || defined(SG)
	#define PBR
#endif

#include "sys/defs.h"
//FTESurf Patch 2171: a Strata specular-only light (no diffuse channel) gets Strata's rough dielectric response, which needs
//the eye vector whatever the material's textures
#if (defined(SOURCERT) || defined(SOURCEGROUP)) && !defined(NOBUMP)
#define STRATASPEC
#endif

//this is the main shader responsible for realtime dlights.

//texture units:
//s0=diffuse, s1=normal, s2=specular, s3=shadowmap
//custom modifiers:
//PCF(shadowmap)
//CUBEPROJ(projected cubemap)
//SPOT(projected circle
//CUBESHADOW

#if 0 && defined(GL_ARB_texture_gather) && defined(PCF) 
#extension GL_ARB_texture_gather : enable
#endif

#ifdef UPPERLOWER
#define UPPER
#define LOWER
#endif
//FTESurf: one draw for a run of one surface lit by this light (gl_backend.c GLBE_SubmitPassInstancedRun), 17 vec4s a model
//in the fte_instances block, the values its single draw's uniforms have: its model-view-projection's columns, its pose
//(the first vertices of its two frames in s_posedata and their weights, or x below 0 for the run's vertex attributes), the
//light's texture projection, the light's position and direction and the eye in the model's space, its rotation, its colours
#ifdef INSTANCED
	#ifdef VERTEX_SHADER
		layout(std140) uniform fte_instances
		{
			highp vec4 inst_data[INST_UBO_MAX*18];
		};
		uniform highp sampler2D s_posedata;
		#define instfetch(k) (inst_data[gl_InstanceID*17 + (k)])
		#define m_modelviewprojection mat4(instfetch(0), instfetch(1), instfetch(2), instfetch(3))
		#define l_cubematrix mat4(instfetch(5), instfetch(6), instfetch(7), instfetch(8))
		#define l_lightposition (instfetch(9).xyz)
		#define l_lightdirection (instfetch(10).xyz)
		#define e_eyepos (instfetch(11).xyz)
		#define m_model mat4(vec4(instfetch(12).xyz, 0.0), vec4(instfetch(13).xyz, 0.0), vec4(instfetch(14).xyz, 0.0), vec4(0.0, 0.0, 0.0, 1.0))
		//three texels a vertex of a frame: its position and normal, then its s and t vectors
		vec4 instpose(int t)
		{
			return texelFetch(s_posedata, ivec2(t & 2047, t >> 11), 0);
		}
	#endif
	#if defined(UPPER) || defined(LOWER)
		flat varying mediump vec3 inst_uppercolour;
		flat varying mediump vec3 inst_lowercolour;
		#ifdef FRAGMENT_SHADER
			#define e_uppercolour inst_uppercolour
			#define e_lowercolour inst_lowercolour
		#endif
	#endif
	#ifdef REFLECTCUBEMASK
		flat varying mat3 inst_rotation;
		#ifdef FRAGMENT_SHADER
			#define m_model mat4(inst_rotation)
		#endif
	#endif
#endif

//if there's no vertex normals known, disable some stuff.
//FIXME: this results in dupe permutations.
#ifdef NOBUMP
#undef SPECULAR
#undef BUMP
#undef OFFSETMAPPING
#endif

#if !defined(TESS_CONTROL_SHADER)
	varying vec2 tcbase;
	varying vec3 lightvector;
#ifdef SOURCEGROUP
	varying vec3 groupWorld;
	varying vec3 groupS, groupT, groupN;
#endif
	#if defined(VERTEXCOLOURS)
		varying mediump vec4 vc;
	#endif
	#if defined(SPECULAR) || defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
		varying vec3 eyevector;
	#endif
	#ifdef REFLECTCUBEMASK
		varying mediump mat3 invsurface;
	#endif
	#if defined(PCF) || defined(CUBE) || defined(SPOT) || defined(ORTHO)
		varying vec4 vtexprojcoord;
	#endif
#endif


#ifdef VERTEX_SHADER
#ifdef TESS
varying vec3 vertex, normal;
#endif
#include "sys/skeletal.h"
void main ()
{
	vec3 n, s, t, w;
#if defined(INSTANCED) && !defined(SKELETAL)
	//as skeletaltransform_wnst: the position the base pass draws (v_position: the first frame by the first weight, plus the
	//second by the second), the first frame's vectors
	vec4 pose = instfetch(4);
	if (pose.x >= 0.0)
	{
		int a = (int(pose.x) + gl_VertexID)*3;
		vec4 a0 = instpose(a), a1 = instpose(a+1), a2 = instpose(a+2);
		w = (a0.xyz*pose.z) + (instpose((int(pose.y) + gl_VertexID)*3).xyz*pose.w);
		n = vec3(a0.w, a1.xy);
		s = vec3(a1.zw, a2.x);
		t = a2.yzw;
	}
	else
	{
		w = v_position;
		n = v_normal;
		s = v_svector;
		t = v_tvector;
	}
	gl_Position = m_modelviewprojection * vec4(w, 1.0);
#else
	gl_Position = skeletaltransform_wnst(w,n,s,t);	//(an instanced run with bones: its model-view-projection, m_modelviewprojection above)
#endif
#ifdef INSTANCED
	#if defined(UPPER) || defined(LOWER)
		inst_uppercolour = instfetch(15).rgb;
		inst_lowercolour = instfetch(16).rgb;
	#endif
	#ifdef REFLECTCUBEMASK
		inst_rotation = mat3(instfetch(12).xyz, instfetch(13).xyz, instfetch(14).xyz);
	#endif
#endif
#if defined(SOURCERT) || defined(SOURCEGROUP)
	mat3 basis = mat3(m_model[0].xyz, m_model[1].xyz, m_model[2].xyz);
	vec3 lensq = vec3(dot(basis[0], basis[0]), dot(basis[1], basis[1]), dot(basis[2], basis[2]));
	vec3 wn = normalize(basis * (n / max(lensq, vec3(1e-8))));
	vec3 ws = normalize(basis * s);
	vec3 wt = normalize(basis * t);
#ifdef SOURCEGROUP
	groupWorld = (m_model * vec4(w, 1.0)).xyz;
	groupS = ws;
	groupT = wt;
	groupN = wn;
#endif
	tcbase = v_texcoord;	//pass the texture coords straight through
#ifdef ORTHO
	vec3 lightminusvertex = basis * -l_lightdirection;
#else
	vec3 lightminusvertex = basis * (l_lightposition - w.xyz);
#endif
#ifdef NOBUMP
	lightvector = lightminusvertex;
#else
	lightvector = vec3(dot(lightminusvertex, ws), dot(lightminusvertex, wt), dot(lightminusvertex, wn));
#endif
#if defined(SPECULAR)||defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
	vec3 eyeminusvertex = basis * (e_eyepos - w.xyz);
	eyevector = vec3(dot(eyeminusvertex, ws), dot(eyeminusvertex, wt), dot(eyeminusvertex, wn));
#endif
#else
n = normalize(n);
s = normalize(s);
t = normalize(t);
	tcbase = v_texcoord;	//pass the texture coords straight through
#ifdef ORTHO
	vec3 lightminusvertex = -l_lightdirection;
	lightvector.x = dot(lightminusvertex, s.xyz);
	lightvector.y = dot(lightminusvertex, t.xyz);
	lightvector.z = dot(lightminusvertex, n.xyz);
#else
	vec3 lightminusvertex = l_lightposition - w.xyz;
	#ifdef NOBUMP
		//the only important thing is distance
		lightvector = lightminusvertex;
	#else
		//the light direction relative to the surface normal, for bumpmapping.
		lightvector.x = dot(lightminusvertex, s.xyz);
		lightvector.y = dot(lightminusvertex, t.xyz);
		lightvector.z = dot(lightminusvertex, n.xyz);
	#endif
#endif
#if defined(SPECULAR)||defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
	vec3 eyeminusvertex = e_eyepos - w.xyz;
	eyevector.x = dot(eyeminusvertex, s.xyz);
	eyevector.y = dot(eyeminusvertex, t.xyz);
	eyevector.z = dot(eyeminusvertex, n.xyz);
#endif
#endif
#if defined(VERTEXCOLOURS)
	vc = v_colour;
#endif
#ifdef REFLECTCUBEMASK
	invsurface = mat3(v_svector, v_tvector, v_normal);
#endif
#if defined(PCF) || defined(SPOT) || defined(CUBE) || defined(ORTHO)
	//for texture projections/shadowmapping on dlights
	vtexprojcoord = (l_cubematrix*vec4(w.xyz, 1.0));
#endif

#ifdef TESS
	vertex = w;
	normal = n;
#endif
}
#endif






#if defined(TESS_CONTROL_SHADER)
layout(vertices = 3) out;

in vec3 vertex[];
out vec3 t_vertex[];
in vec3 normal[];
out vec3 t_normal[];
in vec2 tcbase[];
out vec2 t_tcbase[];
in vec3 lightvector[];
out vec3 t_lightvector[];
#if defined(VERTEXCOLOURS)
in vec4 vc[];
out vec4 t_vc[];
#endif
#if defined(SPECULAR) || defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
in vec3 eyevector[];
out vec3 t_eyevector[];
#endif
void main()
{
	//the control shader needs to pass stuff through
#define id gl_InvocationID
	t_vertex[id] = vertex[id];
	t_normal[id] = normal[id];
	t_tcbase[id] = tcbase[id];
	t_lightvector[id] = lightvector[id];
#if defined(VERTEXCOLOURS)
	t_vc[id] = vc[id];
#endif
#if defined(SPECULAR) || defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
	t_eyevector[id] = eyevector[id];
#endif

	gl_TessLevelOuter[0] = float(r_tessellation_level);
	gl_TessLevelOuter[1] = float(r_tessellation_level);
	gl_TessLevelOuter[2] = float(r_tessellation_level);
	gl_TessLevelInner[0] = float(r_tessellation_level);
}
#endif









#if defined(TESS_EVALUATION_SHADER)
layout(triangles) in;

in vec3 t_vertex[];
in vec3 t_normal[];
in vec2 t_tcbase[];
in vec3 t_lightvector[];
#if defined(VERTEXCOLOURS)
in vec4 t_vc[];
#endif
#if defined(SPECULAR) || defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
in vec3 t_eyevector[];
#endif

#define LERP(a) (gl_TessCoord.x*a[0] + gl_TessCoord.y*a[1] + gl_TessCoord.z*a[2])
void main()
{
#define factor 1.0
	tcbase = LERP(t_tcbase);
	vec3 w = LERP(t_vertex);

	vec3 t0 = w - dot(w-t_vertex[0],t_normal[0])*t_normal[0];
	vec3 t1 = w - dot(w-t_vertex[1],t_normal[1])*t_normal[1];
	vec3 t2 = w - dot(w-t_vertex[2],t_normal[2])*t_normal[2];
	w = w*(1.0-factor) + factor*(gl_TessCoord.x*t0+gl_TessCoord.y*t1+gl_TessCoord.z*t2);

#if defined(PCF) || defined(SPOT) || defined(CUBE) || defined(ORTHO)
	//for texture projections/shadowmapping on dlights
	vtexprojcoord = (l_cubematrix*vec4(w.xyz, 1.0));
#endif

	//FIXME: we should be recalcing these here, instead of just lerping them
	lightvector = LERP(t_lightvector);
#if defined(VERTEXCOLOURS)
	vc = LERP(t_vc);
#endif
#if defined(SPECULAR) || defined(OFFSETMAPPING) || defined(REFLECTCUBEMASK) || defined(PBR) || defined(STRATASPEC)
	eyevector = LERP(t_eyevector);
#endif

	gl_Position = m_modelviewprojection * vec4(w,1.0);
}
#endif











#ifdef FRAGMENT_SHADER

#include "sys/fog.h"
#include "sys/pcf.h"
#ifdef OFFSETMAPPING
#include "sys/offsetmapping.h"
#endif

#include "sys/pbr.h"

#ifdef STRATASPEC
//FTESurf Patch 2171: GGX at roughness 1 (pi*D = 1, V = 0.5/(N.L+N.V)) with F0 0.04, times N.L; unit vectors
float StrataSpec(vec3 n, vec3 l, vec3 v)
{
	float nl = dot(n, l);
	if (nl <= 0.0)
		return 0.0;
	vec3 h = l + v;
	float h2 = dot(h, h);
	float q = 1.0 - (h2 > 0.0 ? max(dot(v, h), 0.0) * inversesqrt(h2) : 0.0);
	return (0.04 + 0.96 * q * q * q * q * q) * nl * 0.5 / (nl + max(dot(n, v), 1e-4));
}
#endif
#ifdef SOURCEGROUP
uniform int l_sourcegroup_count;
uniform vec4 l_sourcegroup_pos[32]; // origin and radius squared
uniform vec4 l_sourcegroup_rgb[32]; // rgb; w >= 1 carries diffuse plus (w - 1) specular, w < 0 specular only
uniform vec4 l_sourcegroup_attn[32]; // FTESurf Patch 2189: l_sourceattn's, per light
#endif

void main ()
{
#ifdef ORTHO
	float colorscale = 1.0;
#else
	float colorscale = max(1.0 - (dot(lightvector, lightvector)/(l_lightradius*l_lightradius)), 0.0);
#ifdef FTE_LIGHTLINEAR
	//the Quake II rerelease's shadow lights (LFLAG_LINEARFALLOFF): linear, as KEX/Q2REPRO's dynamic lights
	if (l_lightlinear > 0.0)
		colorscale = max(l_lightradius - length(lightvector), 0.0) / (l_lightradius + l_lightlinear);
	//Quake II's dynamic lights (LFLAG_Q2FALLOFF), as yquake2's OpenGL 3 shader adds them to the lightmap (256 = one, shown twice as bright)
	else if (l_lightlinear < -2.0)
		colorscale = lightvector.z > 0.0 ? max(l_lightradius + l_lightlinear - length(lightvector), 0.0) * (2.0/256.0) : 0.0;
	//Hexen II's (0 to -1), as GLQuake adds them to the lightmap: by the distance to the wall, then along it; at most minus that, below
	else if (l_lightlinear < 0.0)
	{
		vec2 along = abs(lightvector.xy);
		colorscale = lightvector.z > 0.0 ? max((l_lightradius - lightvector.z - max(along.x, along.y) - 0.5*min(along.x, along.y)) * (1.0/128.0), 0.0) : 0.0;
	}
#endif
#ifdef SOURCERT
	if (l_sourceattn.x > 0.0 && colorscale > 0.0)
	{	//FTESurf Patch 2189: Source's 1/(c + l*d + q*d^2), faded out over the last quarter of the radius (l_sourceattn.w = 4/r)
		float ld2 = dot(lightvector, lightvector), ld = sqrt(ld2);
		colorscale = clamp(4.0 - ld * l_sourceattn.w, 0.0, 1.0) / max(l_sourceattn.x + ld * (l_sourceattn.y + ld * l_sourceattn.z), 1e-6);
	}
#endif
#endif
#ifdef PCF
	/*filter the light by the shadowmap. logically a boolean, but we allow fractions for softer shadows*/
	if (colorscale > 0.0)	//FTESurf: TBDR: no shadow taps beyond the light's reach (the product is 0 either way)
		colorscale *= ShadowmapFilter(s_shadowmap, vtexprojcoord);
#endif
#if defined(SPOT)
	//filter the colour by the spotlight. nothing behind the light, so we don't get a mirror image: zeroed, not
	//discarded (a discard keeps tile-based gpus from resolving depth/stencil early for the whole draw).
	//clamped outside the cone: a negative light subtracted from float scene targets.
	float spotfront = step(0.0, vtexprojcoord.w);
	vec2 spot = ((vtexprojcoord.st)/max(abs(vtexprojcoord.w), 0.000001));
	colorscale *= spotfront * max(1.0-(dot(spot,spot)), 0.0);
#endif
#ifndef SOURCEGROUP
	//FTESurf: TBDR: out of the light's reach (most of its scissor box) or in its shadow, the sum below adds nothing: what it would
	//write, without its texture reads
	if (colorscale <= 0.0)
	{
	#if defined(SPOT)
		gl_FragColor = vec4(0.0, 0.0, 0.0, spotfront);
	#else
		gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
	#endif
		return;
	}
#endif

//read raw texture samples (offsetmapping munges the tex coords first)
//tile gpus: colours, normals and directions in mediump (half the registers, twice the rate); the light's offset, its reach
//and the coordinates as they were
#ifdef OFFSETMAPPING
	vec2 tcoffsetmap = offsetmap(s_normalmap, tcbase, eyevector);
#define tcbase tcoffsetmap
#endif
#if defined(FLAT)
	mediump vec4 bases = vec4(FLAT, FLAT, FLAT, 1.0);
#else
	mediump vec4 bases = texture2D(s_diffuse, tcbase);
	#ifdef VERTEXCOLOURS
		bases.rgb *= bases.a;
	#endif
#endif
#ifdef UPPER
	mediump vec4 uc = texture2D(s_upper, tcbase);
	bases.rgb += uc.rgb*e_uppercolour*uc.a;
#endif
#ifdef LOWER
	mediump vec4 lc = texture2D(s_lower, tcbase);
	bases.rgb += lc.rgb*e_lowercolour*lc.a;
#endif
#if defined(BUMP) || defined(SPECULAR) || defined(REFLECTCUBEMASK) || defined(PBR)
	mediump vec3 bumps = normalize(vec3(texture2D(s_normalmap, tcbase)) - 0.5);
#elif defined(REFLECTCUBEMASK)
	mediump vec3 bumps = vec3(0.0,0.0,1.0);
#endif
#ifdef SPECULAR
	mediump vec4 specs = texture2D(s_specular, tcbase);
#endif

	#define dielectricSpecular 0.04
	#ifdef SPECULAR
		#ifdef ORM	//pbr-style occlusion+roughness+metalness
			#define occlusion specs.r
			#define roughness clamp(specs.g, 0.04, 1.0)
			#define metalness specs.b
			#define gloss 1.0 //sqrt(1.0-roughness)
			#define ambientrgb (specrgb+col.rgb)
			mediump vec3 specrgb = mix(vec3(dielectricSpecular), bases.rgb, metalness);
			bases.rgb = bases.rgb * (1.0 - dielectricSpecular) * (1.0-metalness);
		#elif defined(SG) //pbr-style specular+glossiness
			//occlusion needs to be baked in. :(
			#define roughness (1.0-specs.a)
			#define gloss specs.a
			#define specrgb specs.rgb
			#define ambientrgb (specs.rgb+col.rgb)
		#else   //blinn-phong
			#define roughness (1.0-specs.a)
			#define gloss specs.a
			#define specrgb specs.rgb
			#define ambientrgb col.rgb
		#endif
	#else
		#define roughness 0.3
		#define specrgb bases.rgb //vec3(dielectricSpecular)
	#endif

#ifdef SOURCEGROUP
	vec3 diff = vec3(0.0);
	for (int i = 0; i < l_sourcegroup_count; ++i)
	{
		vec3 delta = l_sourcegroup_pos[i].xyz - groupWorld;
		vec3 lv = vec3(dot(delta, groupS), dot(delta, groupT), dot(delta, groupN));
		float amt = max(1.0 - dot(lv, lv) / l_sourcegroup_pos[i].w, 0.0);
		if (amt > 0.0 && l_sourcegroup_attn[i].x > 0.0)
		{	//FTESurf Patch 2189: as l_sourceattn
			float gd2 = dot(delta, delta), gd = sqrt(gd2);
			vec4 ga = l_sourcegroup_attn[i];
			amt = clamp(4.0 - gd * ga.w, 0.0, 1.0) / max(ga.x + gd * (ga.y + gd * ga.z), 1e-6);
		}
		if (amt > 0.0)
		{
			vec3 nl = normalize(lv);
			float channel = l_sourcegroup_rgb[i].w;
			vec3 lit = vec3(0.0);
			if (channel >= 1.0)
			{
#if defined(NOBUMP)
				lit = bases.rgb;
#elif defined(BUMP)
				lit = bases.rgb * max(dot(bumps, nl), 0.0);
#else
				lit = bases.rgb * max(nl.z, 0.0);
#endif
			}
#ifdef STRATASPEC
			if (channel < 1.0)
			{	//specular only (-0 when its strength is 0)
	#ifdef BUMP
				lit = vec3(max(-channel, 0.0) * StrataSpec(bumps, nl, normalize(eyevector)));
	#else
				lit = vec3(max(-channel, 0.0) * StrataSpec(vec3(0.0, 0.0, 1.0), nl, normalize(eyevector)));
	#endif
			}
	#ifdef SPECULAR
			else
			{
				vec3 halfdir = normalize(normalize(eyevector) + nl);
				float spec = pow(max(dot(halfdir, bumps), 0.0), FTE_SPECULAR_EXPONENT * gloss)*float(SPECMUL);
				lit += (channel - 1.0) * spec * specrgb;
			}
	#endif
#endif
			diff += amt * l_sourcegroup_rgb[i].rgb * lit;
		}
	}
#elif defined(PBR)
	vec3 diff = DoPBR(bumps, normalize(eyevector), normalize(lightvector), roughness, bases.rgb, specrgb, l_lightcolourscale);
#else
	mediump vec3 diff;
	#ifdef NOBUMP
		//surface can only support ambient lighting, even for lights that try to avoid it.
		diff = bases.rgb * (l_lightcolourscale.x+l_lightcolourscale.y);
	#else
		#ifdef FTE_LIGHTLINEAR
			//yquake2 raises the light 32 units off the surface: one right at a wall lights it too
			//(and GLQuake has no angle in it)
			mediump vec3 nl = normalize(l_lightlinear < 0.0 ? (l_lightlinear < -2.0 ? vec3(lightvector.xy, lightvector.z + 32.0) : vec3(0.0, 0.0, 1.0)) : lightvector);
		#else
			mediump vec3 nl = normalize(lightvector);
		#endif
		#ifdef BUMP
			diff = bases.rgb * (l_lightcolourscale.x + l_lightcolourscale.y * max(dot(bumps, nl), 0.0));
		#else
			//we still do bumpmapping even without bumps to ensure colours are always sane. light.exe does it too.
			diff = bases.rgb * (l_lightcolourscale.x + l_lightcolourscale.y * max(dot(vec3(0.0, 0.0, 1.0), nl), 0.0));
		#endif
	#endif
	#ifdef STRATASPEC
	if (l_lightcolourscale.y == 0.0)
	#ifdef BUMP
		diff += vec3(l_lightcolourscale.z * StrataSpec(bumps, nl, normalize(eyevector)));
	#else
		diff += vec3(l_lightcolourscale.z * StrataSpec(vec3(0.0, 0.0, 1.0), nl, normalize(eyevector)));
	#endif
	else
	#endif
	{
	#ifdef SPECULAR
		mediump vec3 eyedir = normalize(eyevector);
		mediump vec3 halfdir = normalize(eyedir + nl);
		float specdot = max(dot(halfdir, bumps), 0.0);	//(the power's argument in highp)
		mediump float spec = pow(specdot, FTE_SPECULAR_EXPONENT * gloss)*float(SPECMUL);
		diff += l_lightcolourscale.z * spec * specrgb;
	#endif
	}
#endif

#ifdef REFLECTCUBEMASK
	mediump vec3 rtc = reflect(normalize(-eyevector), bumps);	//(a direction: normalised first, a huge map's offset may not fit mediump)
	rtc = rtc.x*invsurface[0] + rtc.y*invsurface[1] + rtc.z*invsurface[2];
	rtc = (m_model * vec4(rtc.xyz,0.0)).xyz;
	diff += texture2D(s_reflectmask, tcbase).rgb * textureCube(s_reflectcube, rtc).rgb;
#endif

#ifdef CUBE
	/*filter the colour by the cubemap projection*/
	diff *= textureCube(s_projectionmap, vtexprojcoord.xyz).rgb;
#endif

#if defined(PROJECTION)
	/*2d projection, not used*/
//	diff *= texture2d(s_projectionmap, shadowcoord);
#endif
#if defined(occlusion) && !defined(NOOCCLUDE)
	diff *= occlusion;
#endif
#if defined(VERTEXCOLOURS)
	diff *= vc.rgb * vc.a;
#endif

#ifndef SOURCEGROUP
	mediump float lightfrac = colorscale;	//(its reach worked out in highp: the offset squared exceeds mediump)
	#ifdef FTE_LIGHTLINEAR
	if (l_lightlinear < 0.0 && l_lightlinear > -2.0)
		diff *= min(lightfrac*l_lightcolour, vec3(-l_lightlinear));	//each of its colours stops there
	else
	#endif
	diff *= lightfrac*l_lightcolour;
#endif
#if defined(SPOT)
	gl_FragColor = vec4(fog3additive(diff), spotfront);	//behind the light: adds nothing, as the discard did
#else
	gl_FragColor = vec4(fog3additive(diff), 1.0);
#endif
}
#endif

