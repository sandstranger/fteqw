!!ver 100 150
!!permu TESS
!!permu FRAMEBLEND
!!permu SKELETAL
!!permu INSTANCED	// FTESurf: one draw for a run of shadow casters of one surface (gl_backend.c GLBE_SubmitPassInstancedRun)
!!samps =ALPHASHADOW diffuse
!!cvardf r_tessellation_level=5

#include "sys/defs.h"

//standard shader used for drawing shadowmap depth.
//also used for masking off portals and other things that want depth and no colour.
//must support skeletal and 2-way vertex blending or Bad Things Will Happen.
//the vertex shader is responsible for calculating lighting values.

#ifdef VERTEX_SHADER
#ifdef INSTANCED
//FTESurf: one draw for a run of shadow casters of one surface (gl_backend.c GLBE_SubmitPassInstancedRun), 5 vec4s each in
//the fte_instances block: the model-view-projection's columns, then the pose - the first vertices of its two frames in
//s_posedata and their weights (e_vblend's), or x below 0 for the run's own vertex attributes (brush models, bones, one pose)
layout(std140) uniform fte_instances
{
	vec4 inst_data[INST_UBO_MAX*18];
};
uniform highp sampler2D s_posedata;
#define m_modelviewprojection mat4(inst_data[gl_InstanceID*5], inst_data[gl_InstanceID*5+1], inst_data[gl_InstanceID*5+2], inst_data[gl_InstanceID*5+3])
vec3 instpose(int v)
{
	int t = v*3;	//three texels a vertex: its position first (gl_backend.c GLBE_InstancePoseTex)
	return texelFetch(s_posedata, ivec2(t & 2047, t >> 11), 0).xyz;
}
#endif
#include "sys/skeletal.h"
#if defined(ALPHASHADOW) && !defined(TESS)
varying vec2 tc;	//FTESurf Patch 1768: an alpha-tested caster (#ALPHASHADOW#MASK=ref[#MASKLT]) leaves its holes out of the depth map
#endif
#ifdef TESS
varying vec3 vertex;
varying vec3 normal;
#endif
void main ()
{
#ifdef TESS
	skeletaltransform_n(normal);
	vertex = v_position;
#else
#if defined(INSTANCED) && !defined(SKELETAL)
	vec4 pose = inst_data[gl_InstanceID*5+4];
	vec3 p = v_position;
	if (pose.x >= 0.0)	//as v_position: the first frame by the first weight, plus the second by the second
		p = (instpose(int(pose.x) + gl_VertexID)*pose.z) + (instpose(int(pose.y) + gl_VertexID)*pose.w);
	gl_Position = m_modelviewprojection * vec4(p, 1.0);
#else
	gl_Position = skeletaltransform();	//(an instanced run with bones: its model-view-projection, m_modelviewprojection above)
#endif
#ifdef ALPHASHADOW
	tc = v_texcoord;
#endif
#endif
}
#endif



#if defined(TESS_CONTROL_SHADER)
layout(vertices = 3) out;

in vec3 vertex[];
out vec3 t_vertex[];
in vec3 normal[];
out vec3 t_normal[];

void main()
{
	//the control shader needs to pass stuff through
#define id gl_InvocationID
	t_vertex[id] = vertex[id];
	t_normal[id] = normal[id];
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

#define LERP(a) (gl_TessCoord.x*a[0] + gl_TessCoord.y*a[1] + gl_TessCoord.z*a[2])
void main()
{
#define factor 1.0
	vec3 w = LERP(t_vertex);

	vec3 t0 = w - dot(w-t_vertex[0],t_normal[0])*t_normal[0];
	vec3 t1 = w - dot(w-t_vertex[1],t_normal[1])*t_normal[1];
	vec3 t2 = w - dot(w-t_vertex[2],t_normal[2])*t_normal[2];
	w = w*(1.0-factor) + factor*(gl_TessCoord.x*t0+gl_TessCoord.y*t1+gl_TessCoord.z*t2);

	gl_Position = m_modelviewprojection * vec4(w,1.0);
}
#endif








#ifdef FRAGMENT_SHADER
#if defined(ALPHASHADOW) && !defined(TESS)
varying vec2 tc;
#endif
void main ()
{
#if defined(ALPHASHADOW) && !defined(TESS) && defined(MASK)
#ifdef MASKLT
	if (texture2D(s_diffuse, tc).a < float(MASK))
#else
	if (texture2D(s_diffuse, tc).a >= float(MASK))
#endif
		discard;
#endif
	//must always draw something, supposedly. It might as well be black.
	gl_FragColor = vec4(0, 0, 0, 1);
}
#endif

