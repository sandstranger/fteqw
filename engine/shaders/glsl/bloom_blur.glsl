!!samps 1
//apply gaussian filter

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
/*offset should be 1.2 pixels away from the center*/
uniform vec3 e_glowmod;
void main ()
{
#ifdef BOTH
//both directions in one pass (tile gpus: a pass less to write out and read back)
	vec2 x = vec2(e_glowmod.s, 0.0), y = vec2(0.0, e_glowmod.t);
	gl_FragColor =
		0.140625 * texture2D(s_t0, tc) +
		0.1171875 * (texture2D(s_t0, tc - x) + texture2D(s_t0, tc + x) + texture2D(s_t0, tc - y) + texture2D(s_t0, tc + y)) +
		0.09765625 * (texture2D(s_t0, tc - x - y) + texture2D(s_t0, tc + x - y) + texture2D(s_t0, tc - x + y) + texture2D(s_t0, tc + x + y));
#else
	gl_FragColor =
		0.3125 * texture2D(s_t0, tc - e_glowmod.st) +
		0.375 * texture2D(s_t0, tc) +
		0.3125 * texture2D(s_t0, tc + e_glowmod.st);
#endif
}
#endif
