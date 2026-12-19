!!ver 100-450
!!samps 1
!!cvarf shadows=0
!!cvarf r_dither=0
//this shader is applies gamma/contrast/brightness to the source image, and dumps it out.

varying vec2 tc;
varying mediump vec4 vc;	//gamma, contrast, brightness, contrastboost
uniform float cvar_r_dither;	//FTESurf Patch 1785: the noise always, not only when the picture changed
varying mediump float vchanged;	//whether the gamma changes anything whatever the pixel: once a vertex, not a test of six a pixel

#ifdef VERTEX_SHADER
attribute vec2 v_texcoord;
attribute vec4 v_colour;
void main ()
{
	tc = vec2(v_texcoord.s, 1.0-v_texcoord.t);
	vc = v_colour;
	vchanged = (v_colour.r != 1.0 || v_colour.g != 1.0 || v_colour.b != 0.0 || v_colour.a != 1.0 || cvar_r_dither > 0.0) ? 1.0 : 0.0;
	gl_Position = ftetransform();
}
#endif
#ifdef FRAGMENT_SHADER
uniform mediump float cvar_shadows;
void main ()
{
//tile gpus: the colour maths in mediump. Its epsilons stay above mediump's smallest normal number (one flushed to 0 makes
//0/0 a NaN); below them the lift is 0 anyway (y under 2/255), so nothing changes. The power and the noise in highp: a
//dark level to the gamma's power leaves mediump's range, and the noise's fractions need the pixel's position whole.
#ifdef FBFETCH
	mediump vec3 t = fte_lastfragment.rgb;	//the pixel as it stands in tile memory: no copy of the screen
#else
	mediump vec3 t = texture2D(s_t0, tc).rgb;
#endif
	mediump float y = max(dot(t, vec3(0.2126, 0.7152, 0.0722)), 0.0);
	mediump float lift = 0.14 * clamp(cvar_shadows, 0.0, 1.0) *
		smoothstep(2.0/255.0, 0.04, y) * (1.0 - smoothstep(0.04, 0.65, y));
	// Scale luminance rather than RGB independently; leave the black toe alone.
	mediump float peak = max(max(t.r, t.g), t.b);
	lift = min(lift, y * max(0.0, 1.0/max(peak, 1.0/1024.0) - 1.0));
	t *= 1.0 + lift/max(y, 1.0/1024.0);
	t = vc.a * t/((vc.a-1.0)*t + 1.0);
	vec3 tp = max(t, vec3(0.0));
	t = pow(tp, vec3(vc.r))*vc.g + vc.b;
	// Stable, sub-LSB interleaved noise: no temporal shimmer or lifted black floor.
	float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
	mediump float changed = (lift > 0.0 || vchanged > 0.5) ? 1.0 : 0.0;
	mediump float toe = smoothstep(2.0/255.0, 0.04, y);
	gl_FragColor = vec4(t + vec3(noise * changed * toe / 255.0), 1.0);
}
#endif
