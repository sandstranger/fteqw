/*
==============================================================================================

r_passtrace N: the render passes a tile based GPU runs for a frame's GL calls, on the phone and with any driver

While it is on, the qgl entry points of the GLES renderer are the tracer's, which count what each pass loads into the
tiles and stores from them: a pass begins with the first draw or clear after a framebuffer is bound; an attachment
its framebuffer does not clear (whole, before any draw) and that was not invalidated since its last pass is loaded;
the pass ends at the next bind of another framebuffer, a blit, a copy, a read back or the swap. That is what a
tiler's driver has to do for those calls (the counting of the desktop stand's tracer); a driver may do worse, never
better. The bytes a pixel are each attachment's own (its format; a multisample renderbuffer's samples when they are
real storage, the render target pool tells: render-to-texture samples stay on the tile). The copies (blits, screen
copies into textures, image copies) are counted in MB too, and the uploads a frame: buffer data, sub data, maps,
unmaps, buffer copies, texture images and sub images (compressed too), storage, mipmaps - each with its calls and MB.
Under ANGLE the report also has ANGLE's own counters of the frame (GL_AMD_performance_monitor: its render passes,
attachment loads and stores, unresolves of its emulated multisampled render-to-texture).

Every N frames a line in the console (and so the log): the passes and loads of a frame (lowest..highest over the N
frames), the MB loaded, stored and copied, a line of the uploads, then the passes of the frame with the most loads
when there were any, else of the frame with the most passes when the frames differ, or of a frame when its passes
changed since the last report. 0: the qgl pointers are the renderer's own again, nothing is counted. GL calls of
other threads pass through.

r_passtrace_angle 1 (ANGLE): its counters are read around every traced call (the uploads, maps and draw/read buffer
choices too), and the listing of a frame, given at every report, says where ANGLE began a render pass or loaded an
attachment ("in" the call, or "before" it: in a call not traced since the last one). ANGLE counts a render pass where
it begins it, its loads where it ends it. Slow.

r_anglecounters N (ANGLE): every N frames each of ANGLE's counters (all of them: render passes, attachment loads,
stores, clears, resolves and unresolves, ghosted buffers, descriptor writes, pipeline cache misses...), its mean a
frame over the N frames and its value now, read at each frame's end before the swap. Without r_passtrace too.

glFlush/glFinish are no-ops on Android (glquake.h): nothing to hook there.

Included by gl_vidcommon.c, where the qgl pointers live; GL_Init (a new context) drops the hooks, the next swap puts
them back (GL_PassTrace_EndFrame, from GLVID_SwapBuffers).

==============================================================================================
*/

#if defined(GLQUAKE) && !defined(GL_STATIC)

#if defined(__unix__) || defined(__ANDROID__) || defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#define PT_HAVE_DLADDR	//the upload sites' modules and offsets
#if defined(__GLIBC__) && !defined(__USE_GNU)
typedef struct {const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr;} Dl_info;	//(glibc: _GNU_SOURCE only)
extern int dladdr(const void *addr, Dl_info *info);
#endif
#endif

static cvar_t r_passtrace = CVARD("r_passtrace", "0", "Every N frames a report in the console: the render passes a tile based GPU runs for a frame, what each loads and stores (the attachments' own bytes a pixel), the MB copied, the uploads a frame (buffer data, sub data, maps, unmaps, texture images, with their MB), counted from the GL calls, any driver; under ANGLE also ANGLE's own counters of the frame. 0 off.");
static cvar_t r_passtrace_angle = CVARD("r_passtrace_angle", "0", "With r_passtrace under ANGLE: its counters read around every traced GL call, the listing of every report says where ANGLE began its render passes and loaded attachments (slow).");
static cvar_t r_anglecounters = CVARD("r_anglecounters", "0", "Every N frames (ANGLE): all of ANGLE's counters (GL_AMD_performance_monitor: render passes, attachment loads, stores, clears, resolves and unresolves, ghosted buffers, descriptor writes...), their mean a frame over the N frames and their value now. 0 off.");

static void *(*pt_getgl)(char *name);	//GL_Init's, for ANGLE's performance monitor
static void (APIENTRY *pt_getrenderbufferparameteriv)(GLenum target, GLenum pname, GLint *params);	//(no qgl pointer of it)

enum {PT_C0, PT_C1, PT_C2, PT_DS, PT_NUM};
static const char *pt_attname[PT_NUM] = {"c0", "c1", "c2", "ds"};

#define PT_MAXFB 1024
typedef struct
{
	GLuint		id;
	qboolean	known;
	qboolean	sized;				//the bytes below asked of GL (while it was bound)
	qboolean	present[PT_NUM];
	qboolean	invalid[PT_NUM];	//invalidated (or never drawn) since its last pass: the next one need not load it
	int			bytes[PT_NUM];		//a pixel of it in memory: its format, the samples of a renderbuffer kept in memory
	qboolean	stencil;			//the depth attachment has stencil too: a clear of the depth alone leaves it to load
} ptfb_t;
static ptfb_t pt_fbs[PT_MAXFB];

static qboolean	pt_installed;
static GLuint	pt_drawfb, pt_readfb;
static int		pt_vpw, pt_vph;
static qboolean	pt_scissoron;
static int		pt_scx, pt_scy, pt_scw = 1<<30, pt_sch = 1<<30;
static qboolean	pt_depthmask = true, pt_colormask = true;

static struct
{
	qboolean	live;
	GLuint		fb;
	int			w, h, draws;
	qboolean	touched;
	qboolean	load[PT_NUM], store[PT_NUM];
} pt_pass;

//a frame's listing: it grows (r_passtrace_angle's lines), up to PT_TEXTMAX
typedef struct
{
	char	*data;
	size_t	len, max;
	qboolean cut;
} pttext_t;
#define PT_TEXTMAX (4u<<20)

//the uploads a frame
enum {PTU_BUFFERDATA, PTU_BUFFERSUBDATA, PTU_MAPRANGE, PTU_MAP, PTU_UNMAP, PTU_FLUSHMAPPED, PTU_FENCEWAIT, PTU_COPYBUFFER, PTU_BUFFERSTORAGE,
	PTU_TEXIMAGE, PTU_TEXSUBIMAGE, PTU_COMPRESSED, PTU_TEXSTORAGE, PTU_MIPMAP, PTU_NUM};
static const char *pt_uploadname[PTU_NUM] = {"BufferData", "BufferSubData", "MapBufferRange", "MapBuffer", "UnmapBuffer",
	"FlushMappedBufferRange", "FenceWaits", "CopyBufferSubData", "BufferStorage", "TexImage", "TexSubImage", "CompressedTex(Sub)Image", "TexStorage", "GenerateMipmap"};

static pttext_t	pt_frametext;
static int		pt_framepasses, pt_frameloads, pt_framecolorloads, pt_framedepthloads;
static double	pt_frameloadmb, pt_framestoremb, pt_framecopymb;
static int		pt_frameuploads[PTU_NUM];
static double	pt_frameuploadmb[PTU_NUM];
static long long pt_frameanglepasses;

static struct
{
	int			frames;
	int			minpasses, maxpasses, minloads, maxloads, maxcolorloads, maxdepthloads;
	double		loadmb, storemb, copymb;
	int			uploads[PTU_NUM], maxuploads[PTU_NUM];
	double		uploadmb[PTU_NUM];
	int			worstloads;
	pttext_t	worsttext;	//the passes of the frame with the most loads
	pttext_t	lasttext;
	int			mostpasses;
	pttext_t	mosttext;	//the passes of the first frame with the most passes
} pt_win;
static int pt_lastreportedpasses = -1;
static qboolean pt_anglecalls;	//r_passtrace_angle in effect (ANGLE's counters found)

static qboolean PT_Ours(void)
{
	return Sys_IsMainThread();
}

static void PT_TextAppendV(pttext_t *t, const char *fmt, va_list argptr)
{
	char line[1024];
	int n = vsnprintf(line, sizeof(line), fmt, argptr);
	if (n <= 0)
		return;
	if (n >= (int)sizeof(line))
		n = sizeof(line) - 1;
	if (t->len + n + 1 > PT_TEXTMAX)
	{
		t->cut = true;
		return;
	}
	if (t->len + n + 1 > t->max)
	{
		size_t max = t->max ? t->max : 16384;
		while (max < t->len + n + 1)
			max *= 2;
		t->data = BZ_Realloc(t->data, max);
		t->max = max;
	}
	memcpy(t->data + t->len, line, n);
	t->len += n;
	t->data[t->len] = 0;
}

static void PT_Append(const char *fmt, ...)
{
	va_list argptr;
	va_start(argptr, fmt);
	PT_TextAppendV(&pt_frametext, fmt, argptr);
	va_end(argptr);
}

static void PT_TextCopy(pttext_t *dst, const pttext_t *src)
{
	if (dst->max < src->len + 1)
	{
		dst->data = BZ_Realloc(dst->data, src->len + 1);
		dst->max = src->len + 1;
	}
	if (src->len)
		memcpy(dst->data, src->data, src->len);
	dst->len = src->len;
	dst->data[dst->len] = 0;
	dst->cut = src->cut;
}

static void PT_TextClear(pttext_t *t)
{
	t->len = 0;
	t->cut = false;
	if (t->data)
		t->data[0] = 0;
}

static void PT_TextFree(pttext_t *t)
{
	BZ_Free(t->data);
	memset(t, 0, sizeof(*t));
}

//the bytes a pixel of what is at point of the framebuffer bound to target: its components' bits rounded up to a power
//of two, times the samples of a renderbuffer kept in memory (the pool's real multisample storage); 0 nothing there.
//The window's: GL_BACK, GL_DEPTH, GL_STENCIL. (No glGetError here: the renderer's own checks must see their errors.)
static int PT_PointBytes(GLenum target, qboolean depthstencil, qboolean window, GLenum colourpoint)
{
	GLenum point = depthstencil ? (window ? 0x1801/*GL_DEPTH*/ : 0x8D00/*DEPTH_ATTACHMENT*/) : colourpoint;
	GLenum spoint = window ? 0x1802/*GL_STENCIL*/ : 0x8D20/*STENCIL_ATTACHMENT*/;
	GLint type = 0, stype = 0, bits = 0, v;
	int bytes;
	if (!qglGetFramebufferAttachmentParameteriv)
		return 4;
	qglGetFramebufferAttachmentParameteriv(target, point, 0x8CD0/*OBJECT_TYPE*/, &type);
	if (depthstencil)
	{
		qglGetFramebufferAttachmentParameteriv(target, spoint, 0x8CD0, &stype);
		if (!type)
		{
			type = stype;
			point = spoint;
		}
	}
	if (!type)
		return 0;
	if (depthstencil)
	{
		if (point != spoint)
		{
			v = 0;
			qglGetFramebufferAttachmentParameteriv(target, point, 0x8216/*DEPTH_SIZE*/, &v);
			bits += v;
		}
		if (stype)
		{
			v = 0;
			qglGetFramebufferAttachmentParameteriv(target, spoint, 0x8217/*STENCIL_SIZE*/, &v);
			bits += v;
		}
	}
	else
	{
		GLenum q;
		for (q = 0x8212/*RED_SIZE*/; q <= 0x8215/*ALPHA_SIZE*/; q++)
		{
			v = 0;
			qglGetFramebufferAttachmentParameteriv(target, point, q, &v);
			bits += v;
		}
	}
	for (bytes = 1; bytes * 8 < bits; bytes *= 2)
		;
	if (type == 0x8D41/*GL_RENDERBUFFER*/)
	{
		GLint name = 0;
		int samples;
		qglGetFramebufferAttachmentParameteriv(target, point, 0x8CD1/*OBJECT_NAME*/, &name);
		samples = GLRT_RenderbufferSamplesInMemory(name);
		if (samples > 1)
			bytes *= samples;
	}
	return bytes;
}

//what the framebuffer bound to target has attached and the bytes a pixel of each, asked once
static void PT_Size(ptfb_t *fb, GLenum target)
{
	static const GLenum points[PT_DS] = {0x8CE0, 0x8CE1, 0x8CE2};
	int i;
	fb->sized = true;
	if (fb->id == 0)
	{
		//the window: colour and depth/stencil
		int c = PT_PointBytes(target, false, true, 0x0405/*GL_BACK*/);
		int d = PT_PointBytes(target, true, true, 0);
		fb->bytes[PT_C0] = c > 0 ? c : 4;
		fb->bytes[PT_DS] = d > 0 ? d : 4;
		return;
	}
	for (i = 0; i < PT_NUM; i++)
	{
		int bytes = PT_PointBytes(target, i == PT_DS, false, i < PT_DS ? points[i] : 0);
		fb->present[i] = bytes > 0;
		fb->bytes[i] = bytes > 0 ? bytes : 4;
		if (i == PT_DS && bytes > 0 && qglGetFramebufferAttachmentParameteriv)
		{
			GLint stype = 0;
			qglGetFramebufferAttachmentParameteriv(target, 0x8D20, 0x8CD0, &stype);
			fb->stencil = stype != 0;
		}
	}
}

static ptfb_t *PT_Lookup(GLuint id)
{
	ptfb_t *fb = &pt_fbs[id % PT_MAXFB];
	int i;
	if (fb->known && fb->id == id)
		return fb;
	memset(fb, 0, sizeof(*fb));
	fb->id = id;
	fb->known = true;
	for (i = 0; i < PT_NUM; i++)
		fb->bytes[i] = 4;
	if (id == 0)
	{
		//the window: colour and depth/stencil, nothing of it kept from the frame before
		fb->present[PT_C0] = fb->present[PT_DS] = true;
		fb->invalid[PT_C0] = fb->invalid[PT_DS] = true;
		fb->stencil = true;
	}
	if (id == pt_drawfb)
		PT_Size(fb, 0x8CA9/*GL_DRAW_FRAMEBUFFER*/);	//made before the tracer started (it is bound now)
	return fb;
}

//a texture's bytes a texel (bound for the question, then the old binding back): 4 when GL can't tell
static int PT_TextureBytes(GLuint tex, GLenum target)
{
	GLenum binding, face = target;
	GLint old = 0, v, bits = 0;
	GLenum q;
	int bytes;
	if (target == 0x8D41/*GL_RENDERBUFFER*/)
	{
		if (!pt_getrenderbufferparameteriv && pt_getgl)
			pt_getrenderbufferparameteriv = pt_getgl("glGetRenderbufferParameteriv");
		if (!qglBindRenderbufferEXT || !pt_getrenderbufferparameteriv)
			return 4;
		qglGetIntegerv(0x8CA7/*RENDERBUFFER_BINDING*/, &old);
		qglBindRenderbufferEXT(0x8D41, tex);
		for (q = 0x8D50/*RENDERBUFFER_RED_SIZE*/; q <= 0x8D55/*RENDERBUFFER_STENCIL_SIZE*/; q++)
		{
			v = 0;
			pt_getrenderbufferparameteriv(0x8D41, q, &v);
			bits += v;
		}
		qglBindRenderbufferEXT(0x8D41, old);
	}
	else
	{
		switch (target)
		{
		case 0x0DE1: binding = 0x8069; break;	//2D
		case 0x8C1A: binding = 0x8C1D; break;	//2D array
		case 0x806F: binding = 0x806A; break;	//3D
		case 0x8513: binding = 0x8514; face = 0x8515; break;	//cube: its +X face
		default: return 4;
		}
		if (!qglGetTexLevelParameteriv)
			return 4;
		qglGetIntegerv(binding, &old);
		qglBindTexture(target, tex);
		for (q = 0x805C/*TEXTURE_RED_SIZE*/; q <= 0x805F/*TEXTURE_ALPHA_SIZE*/; q++)
		{
			v = 0;
			qglGetTexLevelParameteriv(face, 0, q, &v);
			bits += v;
		}
		v = 0;
		qglGetTexLevelParameteriv(face, 0, 0x884A/*TEXTURE_DEPTH_SIZE*/, &v);
		bits += v;
		v = 0;
		qglGetTexLevelParameteriv(face, 0, 0x88F1/*TEXTURE_STENCIL_SIZE*/, &v);
		bits += v;
		qglBindTexture(target, old);
	}
	if (bits <= 0)
		return 4;
	for (bytes = 1; bytes * 8 < bits; bytes *= 2)
		;
	return bytes;
}

//the bytes of w*h*d texels of an upload in this format and type
static double PT_UploadMB(GLenum format, GLenum type, GLsizei w, GLsizei h, GLsizei d)
{
	int comps, size;
	switch (format)
	{
	case 0x1903: case 0x8D94: case 0x1906: case 0x1909: case 0x1902: case 0x1901:	//red, red int, alpha, luminance, depth, stencil
		comps = 1; break;
	case 0x8227: case 0x8228: case 0x190A: case 0x84F9:	//rg, rg int, luminance alpha, depth stencil
		comps = 2; break;
	case 0x1907: case 0x8D98:	//rgb, rgb int
		comps = 3; break;
	default:	//rgba, rgba int, bgra
		comps = 4; break;
	}
	switch (type)
	{
	case 0x1400: case 0x1401:	//(unsigned) byte
		size = comps; break;
	case 0x1402: case 0x1403: case 0x140B: case 0x8D61:	//(unsigned) short, half float (and OES's)
		size = comps * 2; break;
	case 0x8363: case 0x8033: case 0x8034:	//565, 4444, 5551
		size = 2; break;
	case 0x8368: case 0x8C3B: case 0x8C3E: case 0x84FA:	//2_10_10_10_rev, 10f_11f_11f_rev, 5_9_9_9_rev, 24_8
		size = 4; break;
	case 0x8DAD:	//float 32 + 24_8
		size = 8; break;
	default:	//(unsigned) int, float
		size = comps * 4; break;
	}
	return (double)w * h * (d > 0 ? d : 1) * size / 1e6;
}

/*where the uploads come from: the engine's call site of each hooked function (the hook's return address), its module and
offset (dladdr) in the report, for llvm-symbolizer against the unstripped library of the build*/
#define PT_MAXSITES 128
static struct
{
	int		kind;
	void	*site;
	int		calls;
	double	mb;
} pt_sites[PT_MAXSITES];
static int pt_numsites;
static void PT_UploadAt(int kind, double mb, void *site)
{
	int i;
	if (!PT_Ours())
		return;
	pt_frameuploads[kind]++;
	pt_frameuploadmb[kind] += mb;
	for (i = 0; i < pt_numsites; i++)
		if (pt_sites[i].site == site && pt_sites[i].kind == kind)
			break;
	if (i == pt_numsites)
	{
		if (pt_numsites == PT_MAXSITES)
			return;
		pt_numsites++;
		pt_sites[i].kind = kind;
		pt_sites[i].site = site;
		pt_sites[i].calls = 0;
		pt_sites[i].mb = 0;
	}
	pt_sites[i].calls++;
	pt_sites[i].mb += mb;
}
#if defined(__GNUC__) || defined(__clang__)
#define PT_Upload(kind, mb) PT_UploadAt(kind, mb, __builtin_return_address(0))	//(in a hook: the engine's call)
#else
#define PT_Upload(kind, mb) PT_UploadAt(kind, mb, NULL)
#endif

static void PT_EndPass(const char *why)
{
	ptfb_t *fb;
	double mpx;
	int i;
	if (!pt_pass.live)
		return;
	pt_pass.live = false;
	if (!pt_pass.draws && !pt_pass.touched)
		return;
	fb = PT_Lookup(pt_pass.fb);
	mpx = (double)pt_pass.w * pt_pass.h / 1e6;
	PT_Append("  fbo %u %ix%i draws %i", pt_pass.fb, pt_pass.w, pt_pass.h, pt_pass.draws);
	for (i = 0; i < PT_NUM; i++)
	{
		if (!fb->present[i])
			continue;
		if (pt_pass.load[i])
		{
			PT_Append(" LOAD-%s/%i", pt_attname[i], fb->bytes[i]);
			pt_frameloads++;
			if (i == PT_DS)
				pt_framedepthloads++;
			else
				pt_framecolorloads++;
			pt_frameloadmb += mpx * fb->bytes[i];
		}
		if (pt_pass.store[i])
		{
			PT_Append(" store-%s/%i", pt_attname[i], fb->bytes[i]);
			pt_framestoremb += mpx * fb->bytes[i];
		}
	}
	PT_Append(" (%s)\n", why);
	pt_framepasses++;
}

static void PT_BeginPass(void)
{
	ptfb_t *fb;
	int i;
	if (pt_pass.live)
		return;
	memset(&pt_pass, 0, sizeof(pt_pass));
	pt_pass.live = true;
	pt_pass.fb = pt_drawfb;
	if (pt_anglecalls)
		PT_Append("  [a pass of fbo %u begins]\n", pt_drawfb);
	pt_pass.w = pt_vpw;
	pt_pass.h = pt_vph;
	fb = PT_Lookup(pt_drawfb);
	for (i = 0; i < PT_NUM; i++)
	{
		pt_pass.load[i] = fb->present[i] && !fb->invalid[i];
		pt_pass.store[i] = fb->present[i];
		fb->invalid[i] = false;
	}
}

static void PT_Draw(void)
{
	if (!PT_Ours())
		return;
	PT_BeginPass();
	if (!pt_pass.draws && !pt_pass.touched)
	{
		pt_pass.w = pt_vpw;
		pt_pass.h = pt_vph;
	}
	else
	{
		pt_pass.w = max(pt_pass.w, pt_vpw);
		pt_pass.h = max(pt_pass.h, pt_vph);
	}
	pt_pass.draws++;
}

static void PT_End(const char *why)
{
	if (PT_Ours())
		PT_EndPass(why);
}

static qboolean PT_FullScissor(void)
{
	return !pt_scissoron || (pt_scx <= 0 && pt_scy <= 0 && pt_scx + pt_scw >= pt_vpw && pt_scy + pt_sch >= pt_vph);
}

static void PT_Invalidate(GLenum target, GLsizei count, const GLenum *attachments)
{
	GLuint id;
	ptfb_t *fb;
	qboolean drawn;
	int i, k;
	if (!PT_Ours())
		return;
	id = target == 0x8CA8/*GL_READ_FRAMEBUFFER*/ ? pt_readfb : pt_drawfb;
	fb = PT_Lookup(id);
	drawn = pt_pass.live && pt_pass.fb == id && (pt_pass.draws || pt_pass.touched);
	for (i = 0; i < count; i++)
	{
		GLenum a = attachments[i];
		if (a == 0x8D00 || a == 0x8D20 || a == 0x821A || a == 0x1801 || a == 0x1802)	//depth, stencil, both (the window's too)
			k = PT_DS;
		else if (a == 0x1800)	//the window's colour
			k = PT_C0;
		else if (a >= 0x8CE0 && a <= 0x8CE2)
			k = a - 0x8CE0;
		else
			continue;
		fb->invalid[k] = true;
		if (drawn)
			pt_pass.store[k] = false;
		else if (pt_pass.live && pt_pass.fb == id)
			pt_pass.load[k] = false;
	}
}

static void PT_Attach(GLenum target, GLenum attachment)
{
	GLuint id;
	ptfb_t *fb;
	int k;
	if (!PT_Ours())
		return;
	id = target == 0x8CA8 ? pt_readfb : pt_drawfb;
	if (pt_pass.live && pt_pass.fb == id)
		PT_EndPass("attach");
	fb = PT_Lookup(id);
	for (k = 0; k < PT_NUM; k++)
	{
		qboolean depth = attachment == 0x8D00 || attachment == 0x8D20 || attachment == 0x821A;
		if ((k == PT_DS && depth) || (k < PT_DS && attachment == 0x8CE0u + k))
		{
			fb->present[k] = true;
			fb->invalid[k] = false;
			if (k == PT_DS)
				fb->stencil = attachment != 0x8D00;	//depth+stencil, or stencil: its own
		}
	}
}

//after the attach call: the bytes of what is attached there now (0: taken off)
static void PT_AttachBytes(GLenum target, GLenum attachment)
{
	GLuint id;
	ptfb_t *fb;
	qboolean depth;
	int k, bytes;
	if (!PT_Ours())
		return;
	id = target == 0x8CA8 ? pt_readfb : pt_drawfb;
	depth = attachment == 0x8D00 || attachment == 0x8D20 || attachment == 0x821A;
	k = depth ? PT_DS : (int)(attachment - 0x8CE0);
	if (k < 0 || k >= PT_NUM || (!depth && k >= PT_DS))
		return;
	if (target == 0x8D40/*GL_FRAMEBUFFER*/)
		target = 0x8CA9;
	bytes = PT_PointBytes(target, depth, false, depth ? 0 : attachment);
	fb = PT_Lookup(id);
	fb->present[k] = bytes > 0;
	if (bytes > 0)
		fb->bytes[k] = bytes;
}

//==========================================================================
//ANGLE's counters (GL_AMD_performance_monitor): ANGLE has one group, monitor 0 only, and keeps its counters up to
//date while a monitor is begun. The pass trace's own few of them (the frame's, and around every call with
//r_passtrace_angle) and r_anglecounters' all of them come from one reading.
//==========================================================================

static void (APIENTRY *pt_perfgroups)(GLint *num, GLsizei size, GLuint *groups);
static void (APIENTRY *pt_perfcounters)(GLuint group, GLint *num, GLint *maxactive, GLsizei size, GLuint *ids);
static void (APIENTRY *pt_perfcounterstring)(GLuint group, GLuint counter, GLsizei size, GLsizei *length, char *name);
static void (APIENTRY *pt_perfbegin)(GLuint monitor);
static void (APIENTRY *pt_perfend)(GLuint monitor);
static void (APIENTRY *pt_perfdata)(GLuint monitor, GLenum pname, GLsizei size, GLuint *data, GLint *written);
static qboolean pt_perfloaded, pt_perfok, pt_monitoron;
static GLuint *pt_perfresults;
static size_t pt_perfresultsize;	//bytes allocated
static GLuint pt_perfcallsize;		//the result size read once, for the readings around every call
static int pt_perfwords;			//of the last reading

typedef struct
{
	const char		*name;
	qboolean		perframe;	//ANGLE resets it at every present, the others keep growing
	int				index;
	unsigned long long last, sum, max;
	qboolean		havelast;
} ptangle_t;
static ptangle_t pt_angle[] =
{
	{"renderPasses", true}, {"colorLoadOpLoads"}, {"depthLoadOpLoads"}, {"stencilLoadOpLoads"},
	{"colorAttachmentUnresolves"}, {"depthAttachmentUnresolves"}, {"stencilAttachmentUnresolves"},
	{"colorStoreOpStores"}, {"depthStoreOpStores"}
};
//r_passtrace_angle: these first four around every traced call, in this order
enum {PT_ANGLE_PASSES, PT_ANGLE_COLOR_LOADS, PT_ANGLE_DEPTH_LOADS, PT_ANGLE_STENCIL_LOADS, PT_ANGLE_CALL_COUNTERS};
static qboolean pt_angleon;		//the pass trace's counters found and the monitor begun
static unsigned long long pt_anglecalllast[PT_ANGLE_CALL_COUNTERS];
static qboolean pt_anglecallhave;

//r_anglecounters: every counter of every group
typedef struct
{
	GLuint		group, counter;
	char		name[96];
	qboolean	perframe;
	qboolean	havelast;
	unsigned long long last, sum;
} ptcounter_t;
static ptcounter_t *pt_allcounters;
static int pt_numallcounters;
static qboolean pt_allsetup;	//enumerated for this context (pt_numallcounters may be 0)
static int pt_allframes;

//the entry points, once a context: false when this is not ANGLE or it has no performance monitor
static qboolean PT_PerfLoad(void)
{
	if (pt_perfloaded)
		return pt_perfok;
	pt_perfloaded = true;
	pt_perfok = false;
	if (!gl_config.angle || !pt_getgl)
		return false;
	pt_perfgroups = pt_getgl("glGetPerfMonitorGroupsAMD");
	pt_perfcounters = pt_getgl("glGetPerfMonitorCountersAMD");
	pt_perfcounterstring = pt_getgl("glGetPerfMonitorCounterStringAMD");
	pt_perfbegin = pt_getgl("glBeginPerfMonitorAMD");
	pt_perfend = pt_getgl("glEndPerfMonitorAMD");
	pt_perfdata = pt_getgl("glGetPerfMonitorCounterDataAMD");
	pt_perfok = pt_perfcounters && pt_perfcounterstring && pt_perfbegin && pt_perfdata;
	return pt_perfok;
}

static void PT_MonitorBegin(void)
{
	if (pt_monitoron || !pt_perfok)
		return;
	pt_perfbegin(0);
	while (qglGetError() != GL_NO_ERROR)
		;
	pt_monitoron = true;
}

//the counter's name: from the zeroed buffer, not the length (ANGLE's is one short: cut there, "renderPasses" never
//matched in PREY)
static void PT_CounterName(GLuint group, GLuint counter, char *name, size_t size)
{
	GLsizei length = 0;
	memset(name, 0, size);
	pt_perfcounterstring(group, counter, size - 1, &length, name);
	name[size - 1] = 0;
}

static void PT_InitAngle(void)
{
	GLint num = 0, maxactive = 0, i;
	GLuint *ids;
	size_t c;
	GLint written = 0;

	pt_angleon = false;
	if (!PT_PerfLoad())
		return;
	pt_perfcounters(0, &num, &maxactive, 0, NULL);
	if (num <= 0 || num > 1024)
		return;
	ids = Z_Malloc(sizeof(*ids) * num);
	pt_perfcounters(0, &num, &maxactive, num, ids);
	for (c = 0; c < countof(pt_angle); c++)
	{
		pt_angle[c].index = -1;
		pt_angle[c].last = pt_angle[c].sum = pt_angle[c].max = 0;
		pt_angle[c].havelast = false;
	}
	for (i = 0; i < num; i++)
	{
		char name[96];
		PT_CounterName(0, ids[i], name, sizeof(name));
		for (c = 0; c < countof(pt_angle); c++)
			if (!strcmp(pt_angle[c].name, name))
				pt_angle[c].index = ids[i];
	}
	Z_Free(ids);
	PT_MonitorBegin();
	pt_perfcallsize = 0;
	pt_perfdata(0, 0x8BC5/*GL_PERFMON_RESULT_SIZE_AMD*/, sizeof(pt_perfcallsize), &pt_perfcallsize, &written);
	if (pt_perfcallsize > (1u << 20))
		pt_perfcallsize = 0;
	pt_anglecallhave = false;
	pt_angleon = true;
}

static void PT_InitAllCounters(void)
{
	static const char *perframe[] = {"renderPasses", "writeDescriptorSets", "flushedOutsideRenderPassCommandBuffers",
		"resolveImageCommands", "descriptorSetAllocations"};
	GLint numgroups = 0, g, i, n = 0;
	GLuint *groups;
	size_t p;

	pt_allsetup = true;
	pt_numallcounters = 0;
	BZ_Free(pt_allcounters);
	pt_allcounters = NULL;
	pt_allframes = 0;
	if (!PT_PerfLoad())
	{
		Con_Printf("r_anglecounters: this context is not ANGLE with GL_AMD_performance_monitor\n");
		return;
	}
	if (pt_perfgroups)
		pt_perfgroups(&numgroups, 0, NULL);
	if (numgroups <= 0)
		numgroups = 1;	//(ANGLE: the one group, 0)
	if (numgroups > 64)
		numgroups = 64;
	groups = Z_Malloc(sizeof(*groups) * numgroups);
	if (pt_perfgroups)
		pt_perfgroups(&numgroups, numgroups, groups);
	for (g = 0; g < numgroups; g++)
	{
		GLint num = 0, maxactive = 0;
		GLuint *ids;
		pt_perfcounters(groups[g], &num, &maxactive, 0, NULL);
		if (num <= 0 || num > 1024)
			continue;
		ids = Z_Malloc(sizeof(*ids) * num);
		pt_perfcounters(groups[g], &num, &maxactive, num, ids);
		pt_allcounters = BZ_Realloc(pt_allcounters, sizeof(*pt_allcounters) * (n + num));
		for (i = 0; i < num; i++)
		{
			ptcounter_t *c = &pt_allcounters[n++];
			memset(c, 0, sizeof(*c));
			c->group = groups[g];
			c->counter = ids[i];
			PT_CounterName(groups[g], ids[i], c->name, sizeof(c->name));
			if (!c->name[0])
				Q_snprintfz(c->name, sizeof(c->name), "group %u counter %u", groups[g], ids[i]);
			for (p = 0; p < countof(perframe); p++)
				if (!strcmp(c->name, perframe[p]))
					c->perframe = true;
		}
		Z_Free(ids);
	}
	Z_Free(groups);
	pt_numallcounters = n;
	PT_MonitorBegin();
	Con_Printf("r_anglecounters: %i counters in %i groups\n", n, numgroups);
}

//the counters as they are now into pt_perfresults (group, counter, 64 bit value: 4 words a counter); false when the
//monitor gave nothing
static qboolean PT_PerfRead(GLuint size)
{
	GLint written = 0;
	if (!size)
	{
		pt_perfdata(0, 0x8BC5/*GL_PERFMON_RESULT_SIZE_AMD*/, sizeof(size), &size, &written);
		if (size == 0 || size > (1u << 20))
			return false;
	}
	if (pt_perfresultsize < size)
	{
		BZ_Free(pt_perfresults);
		pt_perfresults = BZ_Malloc(size);
		pt_perfresultsize = size;
	}
	written = 0;
	pt_perfdata(0, 0x8BC6/*GL_PERFMON_RESULT_AMD*/, size, pt_perfresults, &written);
	pt_perfwords = written > 0 ? (int)(min((size_t)written, (size_t)size) / 4) : 0;
	return pt_perfwords >= 4;
}

static unsigned long long PT_PerfValue(int i)
{
	unsigned long long value;
	memcpy(&value, &pt_perfresults[i + 2], sizeof(value));
	return value;
}

//the frame's end: the pass trace's counters
static void PT_ReadAngle(void)
{
	int i;
	size_t c;
	for (i = 0; i + 4 <= pt_perfwords; i += 4)
	{
		for (c = 0; c < countof(pt_angle); c++)
		{
			ptangle_t *a = &pt_angle[c];
			unsigned long long value, frame;
			qboolean first;
			if (pt_perfresults[i] != 0 || a->index != (int)pt_perfresults[i + 1])
				continue;
			value = PT_PerfValue(i);
			frame = a->perframe ? value : (a->havelast ? value - a->last : 0);
			a->last = value;
			first = !a->havelast && !a->perframe;
			a->havelast = true;
			if (first)
				continue;
			a->sum += frame;
			if (frame > a->max)
				a->max = frame;
		}
	}
}

//the frame's end: all counters, every r_anglecounters frames their report
static void PT_AllCounters(void)
{
	int i, c;
	for (i = 0; i + 4 <= pt_perfwords; i += 4)
	{
		for (c = 0; c < pt_numallcounters; c++)
		{
			ptcounter_t *k = &pt_allcounters[c];
			unsigned long long value;
			if (k->group != pt_perfresults[i] || k->counter != pt_perfresults[i + 1])
				continue;
			value = PT_PerfValue(i);
			//a frame's own count, or what a growing counter gained since the last frame
			if (k->perframe)
				k->sum += value;
			else if (k->havelast)
				k->sum += value >= k->last ? value - k->last : value;
			k->havelast = true;
			k->last = value;
			break;
		}
	}
	if (++pt_allframes < r_anglecounters.ival)
		return;
	Con_Printf("ANGLE counters a frame, the mean over %i frames (the value now: a frame's for the ones ANGLE resets at the present, the total for the others):\n", pt_allframes);
	for (c = 0; c < pt_numallcounters; c++)
	{
		ptcounter_t *k = &pt_allcounters[c];
		if (k->sum || k->last)
			Con_Printf("  %-48s %12.1f (%llu)\n", k->name, (double)k->sum / pt_allframes, k->last);
		k->sum = 0;
	}
	pt_allframes = 0;
}

//r_passtrace_angle: the four counters now
static qboolean PT_AngleNow(unsigned long long now[PT_ANGLE_CALL_COUNTERS])
{
	int i, k, found = 0;
	if (!pt_perfcallsize || !PT_PerfRead(pt_perfcallsize))
		return false;
	for (i = 0; i + 4 <= pt_perfwords; i += 4)
		for (k = 0; k < PT_ANGLE_CALL_COUNTERS; k++)
			if (pt_perfresults[i] == 0 && pt_angle[k].index == (int)pt_perfresults[i + 1])
			{
				now[k] = PT_PerfValue(i);
				found++;
			}
	return found == PT_ANGLE_CALL_COUNTERS;
}

//what ANGLE did since the last reading: "before" a call (in calls not traced), or "in" it
static void PT_AngleCall(const char *name, qboolean in)
{
	unsigned long long now[PT_ANGLE_CALL_COUNTERS];
	long long d[PT_ANGLE_CALL_COUNTERS];
	qboolean changed = false;
	int k;
	if (!pt_anglecalls || !PT_Ours())
		return;
	if (!PT_AngleNow(now))
		return;
	for (k = 0; k < PT_ANGLE_CALL_COUNTERS; k++)
	{
		//(the render passes go back to 0 at the present, the loads keep growing)
		d[k] = !pt_anglecallhave ? 0 : now[k] >= pt_anglecalllast[k] ? (long long)(now[k] - pt_anglecalllast[k]) : (long long)now[k];
		changed |= d[k] != 0;
		pt_anglecalllast[k] = now[k];
	}
	pt_anglecallhave = true;
	if (changed)
	{
		pt_frameanglepasses += d[PT_ANGLE_PASSES];
		PT_Append("  ANGLE: %lld pass begun, loads c %lld d %lld s %lld, %s %s (fbo %u)\n", d[PT_ANGLE_PASSES], d[PT_ANGLE_COLOR_LOADS],
			d[PT_ANGLE_DEPTH_LOADS], d[PT_ANGLE_STENCIL_LOADS], in ? "in" : "before", name, pt_drawfb);
	}
}
#define PT_CALL(name, call) do {PT_AngleCall(name, false); call; PT_AngleCall(name, true);} while(0)

//==========================================================================
//The hooks: each counts, then calls the driver's function
//==========================================================================

static void (APIENTRY *pt_real_BindFramebuffer)(GLenum target, GLuint id);
static void APIENTRY PT_BindFramebuffer(GLenum target, GLuint id)
{
	if (PT_Ours())
	{
		if (target == 0x8D40/*GL_FRAMEBUFFER*/ || target == 0x8CA9/*GL_DRAW_FRAMEBUFFER*/)
		{
			if (id != pt_drawfb)
				PT_EndPass("bind");
			pt_drawfb = id;
		}
		if (target != 0x8CA9)
			pt_readfb = id;
	}
	PT_CALL("glBindFramebuffer", pt_real_BindFramebuffer(target, id));
	if (PT_Ours() && target != 0x8CA8)
	{
		ptfb_t *fb = PT_Lookup(id);
		if (!fb->sized)
			PT_Size(fb, 0x8CA9);
	}
}
static void (APIENTRY *pt_real_Viewport)(GLint x, GLint y, GLsizei w, GLsizei h);
static void APIENTRY PT_Viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
	if (PT_Ours())
	{
		pt_vpw = w;
		pt_vph = h;
	}
	PT_CALL("glViewport", pt_real_Viewport(x, y, w, h));
}
static void (APIENTRY *pt_real_Scissor)(GLint x, GLint y, GLsizei w, GLsizei h);
static void APIENTRY PT_Scissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
	if (PT_Ours())
	{
		pt_scx = x;
		pt_scy = y;
		pt_scw = w;
		pt_sch = h;
	}
	PT_CALL("glScissor", pt_real_Scissor(x, y, w, h));
}
static void (APIENTRY *pt_real_Enable)(GLenum cap);
static void APIENTRY PT_Enable(GLenum cap)
{
	if (cap == GL_SCISSOR_TEST && PT_Ours())
		pt_scissoron = true;
	PT_CALL("glEnable", pt_real_Enable(cap));
}
static void (APIENTRY *pt_real_Disable)(GLenum cap);
static void APIENTRY PT_Disable(GLenum cap)
{
	if (cap == GL_SCISSOR_TEST && PT_Ours())
		pt_scissoron = false;
	PT_CALL("glDisable", pt_real_Disable(cap));
}
static void (APIENTRY *pt_real_DepthMask)(GLboolean flag);
static void APIENTRY PT_DepthMask(GLboolean flag)
{
	if (PT_Ours())
		pt_depthmask = flag != GL_FALSE;
	PT_CALL("glDepthMask", pt_real_DepthMask(flag));
}
static void (APIENTRY *pt_real_ColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
static void APIENTRY PT_ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
	if (PT_Ours())
		pt_colormask = r && g && b && a;
	PT_CALL("glColorMask", pt_real_ColorMask(r, g, b, a));
}
static void (APIENTRY *pt_real_Clear)(GLbitfield mask);
static void APIENTRY PT_Clear(GLbitfield mask)
{
	if (PT_Ours())
	{
		PT_BeginPass();
		if (PT_FullScissor() && !pt_pass.draws)
		{
			if ((mask & GL_COLOR_BUFFER_BIT) && pt_colormask)
				pt_pass.load[PT_C0] = pt_pass.load[PT_C1] = pt_pass.load[PT_C2] = false;
			//the whole depth attachment: with stencil, both
			if ((mask & GL_DEPTH_BUFFER_BIT) && pt_depthmask && (!PT_Lookup(pt_drawfb)->stencil || (mask & GL_STENCIL_BUFFER_BIT)))
				pt_pass.load[PT_DS] = false;
		}
		pt_pass.touched = true;
	}
	PT_CALL("glClear", pt_real_Clear(mask));
}
static void (APIENTRY *pt_real_InvalidateFramebuffer)(GLenum target, GLsizei n, const GLenum *a);
static void APIENTRY PT_InvalidateFramebuffer(GLenum target, GLsizei n, const GLenum *a)
{
	PT_Invalidate(target, n, a);
	PT_CALL("glInvalidateFramebuffer", pt_real_InvalidateFramebuffer(target, n, a));
}
static void (APIENTRY *pt_real_DiscardFramebuffer)(GLenum target, GLsizei n, const GLenum *a);
static void APIENTRY PT_DiscardFramebuffer(GLenum target, GLsizei n, const GLenum *a)
{
	PT_Invalidate(target, n, a);
	PT_CALL("glDiscardFramebufferEXT", pt_real_DiscardFramebuffer(target, n, a));
}
static void (APIENTRY *pt_real_FramebufferTexture2D)(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l);
static void APIENTRY PT_FramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l)
{
	PT_Attach(t, a);
	PT_CALL("glFramebufferTexture2D", pt_real_FramebufferTexture2D(t, a, tt, tex, l));
	PT_AttachBytes(t, a);
}
static void (APIENTRY *pt_real_FramebufferRenderbuffer)(GLenum t, GLenum a, GLenum rt, GLuint rb);
static void APIENTRY PT_FramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb)
{
	PT_Attach(t, a);
	PT_CALL("glFramebufferRenderbuffer", pt_real_FramebufferRenderbuffer(t, a, rt, rb));
	PT_AttachBytes(t, a);
}
static void (APIENTRY *pt_real_FramebufferTexture2DMultisample)(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l, GLsizei s);
static void APIENTRY PT_FramebufferTexture2DMultisample(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l, GLsizei s)
{
	PT_Attach(t, a);
	PT_CALL("glFramebufferTexture2DMultisampleEXT", pt_real_FramebufferTexture2DMultisample(t, a, tt, tex, l, s));
	PT_AttachBytes(t, a);
}
static void (APIENTRY *pt_real_DeleteFramebuffers)(GLsizei n, const GLuint *ids);
static void APIENTRY PT_DeleteFramebuffers(GLsizei n, const GLuint *ids)
{
	GLsizei i;
	if (PT_Ours())
	{
		for (i = 0; i < n; i++)
		{
			if (pt_pass.live && pt_pass.fb == ids[i])
				PT_EndPass("delete");
			if (ids[i])
				pt_fbs[ids[i] % PT_MAXFB].known = false;
		}
	}
	PT_CALL("glDeleteFramebuffers", pt_real_DeleteFramebuffers(n, ids));
}
static void (APIENTRY *pt_real_BlitFramebuffer)(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum q);
static void APIENTRY PT_BlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum q)
{
	if (PT_Ours())
	{
		//read and written in memory (a resolve into an open pass can stay on the tile under ANGLE: an upper bound)
		double before = pt_framecopymb;
		double src = (double)abs(c - a) * abs(d - b) / 1e6, dst = (double)abs(g - e) * abs(h - f) / 1e6;
		ptfb_t *from, *to;
		PT_EndPass("BLIT");
		from = PT_Lookup(pt_readfb);
		to = PT_Lookup(pt_drawfb);
		if (m & GL_COLOR_BUFFER_BIT)
			pt_framecopymb += src * from->bytes[PT_C0] + dst * to->bytes[PT_C0];
		if (m & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT))
			pt_framecopymb += src * from->bytes[PT_DS] + dst * to->bytes[PT_DS];
		PT_Append("  BLIT fbo %u -> %u (%.1f MB)\n", pt_readfb, pt_drawfb, pt_framecopymb - before);
	}
	PT_CALL("glBlitFramebuffer", pt_real_BlitFramebuffer(a, b, c, d, e, f, g, h, m, q));
}
static void PT_CopyTex(GLsizei w, GLsizei h)
{
	double mb;
	if (!PT_Ours())
		return;
	PT_EndPass("COPYTEX");
	mb = 2.0 * w * h * PT_Lookup(pt_readfb)->bytes[PT_C0] / 1e6;	//read and written
	pt_framecopymb += mb;
	PT_Append("  COPYTEX fbo %u %ix%i (%.1f MB)\n", pt_readfb, w, h, mb);
}
static void (APIENTRY *pt_real_CopyTexSubImage2D)(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h);
static void APIENTRY PT_CopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h)
{
	PT_CopyTex(w, h);
	PT_CALL("glCopyTexSubImage2D", pt_real_CopyTexSubImage2D(t, l, xo, yo, x, y, w, h));
}
static void (APIENTRY *pt_real_CopyTexImage2D)(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b);
static void APIENTRY PT_CopyTexImage2D(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b)
{
	PT_CopyTex(w, h);
	PT_CALL("glCopyTexImage2D", pt_real_CopyTexImage2D(t, l, f, x, y, w, h, b));
}
static void (APIENTRY *pt_real_CopyImageSubData)(GLuint a, GLenum b, GLint c, GLint d, GLint e, GLint f, GLuint g, GLenum h, GLint i, GLint j, GLint k, GLint l, GLsizei m, GLsizei n, GLsizei o);
static void APIENTRY PT_CopyImageSubData(GLuint a, GLenum b, GLint c, GLint d, GLint e, GLint f, GLuint g, GLenum h, GLint i, GLint j, GLint k, GLint l, GLsizei m, GLsizei n, GLsizei o)
{
	if (PT_Ours())
	{
		int layers = o > 0 ? o : 1;
		double mb = 2.0 * m * n * layers * PT_TextureBytes(a, b) / 1e6;	//read and written
		PT_EndPass("COPYIMG");
		pt_framecopymb += mb;
		PT_Append("  COPYIMG tex %u -> %u %ix%ix%i (%.1f MB)\n", a, g, m, n, layers, mb);
	}
	PT_CALL("glCopyImageSubData", pt_real_CopyImageSubData(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o));
}
static void (APIENTRY *pt_real_ReadPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, GLvoid *p);
static void APIENTRY PT_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, GLvoid *p)
{
	PT_End("READPIXELS");
	PT_CALL("glReadPixels", pt_real_ReadPixels(x, y, w, h, f, t, p));
}
static void (APIENTRY *pt_real_DrawElements)(GLenum m, GLsizei n, GLenum t, const GLvoid *i);
static void APIENTRY PT_DrawElements(GLenum m, GLsizei n, GLenum t, const GLvoid *i)
{
	PT_Draw();
	PT_CALL("glDrawElements", pt_real_DrawElements(m, n, t, i));
}
static void (APIENTRY *pt_real_DrawRangeElements)(GLenum m, GLuint s, GLuint e, GLsizei n, GLenum t, const GLvoid *i);
static void APIENTRY PT_DrawRangeElements(GLenum m, GLuint s, GLuint e, GLsizei n, GLenum t, const GLvoid *i)
{
	PT_Draw();
	PT_CALL("glDrawRangeElements", pt_real_DrawRangeElements(m, s, e, n, t, i));
}
static void (APIENTRY *pt_real_DrawArrays)(GLenum m, GLint f, GLsizei n);
static void APIENTRY PT_DrawArrays(GLenum m, GLint f, GLsizei n)
{
	PT_Draw();
	PT_CALL("glDrawArrays", pt_real_DrawArrays(m, f, n));
}
static void (APIENTRY *pt_real_DrawElementsInstanced)(GLenum m, GLsizei n, GLenum t, const GLvoid *i, GLsizei c);
static void APIENTRY PT_DrawElementsInstanced(GLenum m, GLsizei n, GLenum t, const GLvoid *i, GLsizei c)
{
	PT_Draw();
	PT_CALL("glDrawElementsInstanced", pt_real_DrawElementsInstanced(m, n, t, i, c));
}
static void (APIENTRY *pt_real_MultiDrawElements)(GLenum m, const GLsizei *n, GLenum t, const GLvoid *const *i, GLsizei c);
static void APIENTRY PT_MultiDrawElements(GLenum m, const GLsizei *n, GLenum t, const GLvoid *const *i, GLsizei c)
{
	PT_Draw();
	PT_CALL("glMultiDrawElements", pt_real_MultiDrawElements(m, n, t, i, c));
}
static void (APIENTRY *pt_real_MultiDrawElementsIndirect)(GLenum m, GLenum t, const void *i, GLsizei c, GLsizei s);
static void APIENTRY PT_MultiDrawElementsIndirect(GLenum m, GLenum t, const void *i, GLsizei c, GLsizei s)
{
	PT_Draw();
	PT_CALL("glMultiDrawElementsIndirect", pt_real_MultiDrawElementsIndirect(m, t, i, c, s));
}

//the uploads: counted a frame, and ANGLE's counters around them (r_passtrace_angle)
static void (APIENTRY *pt_real_BufferData)(GLenum target, GLsizei size, const void *data, GLenum usage);
static void APIENTRY PT_BufferData(GLenum target, GLsizei size, const void *data, GLenum usage)
{
	PT_Upload(PTU_BUFFERDATA, data ? size / 1e6 : 0);
	PT_CALL("glBufferData", pt_real_BufferData(target, size, data, usage));
}
static void (APIENTRY *pt_real_BufferSubData)(GLenum target, GLint offset, GLsizei size, void *data);
static void APIENTRY PT_BufferSubData(GLenum target, GLint offset, GLsizei size, void *data)
{
	PT_Upload(PTU_BUFFERSUBDATA, size / 1e6);
	PT_CALL("glBufferSubData", pt_real_BufferSubData(target, offset, size, data));
}
static void *(APIENTRY *pt_real_MapBufferRange)(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access);
static void *APIENTRY PT_MapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)
{
	void *r;
	PT_Upload(PTU_MAPRANGE, length / 1e6);
	PT_CALL("glMapBufferRange", r = pt_real_MapBufferRange(target, offset, length, access));
	return r;
}
static void *(APIENTRY *pt_real_MapBuffer)(GLenum target, GLenum access);
static void *APIENTRY PT_MapBuffer(GLenum target, GLenum access)
{
	void *r;
	PT_Upload(PTU_MAP, 0);
	PT_CALL("glMapBuffer", r = pt_real_MapBuffer(target, access));
	return r;
}
static GLboolean (APIENTRY *pt_real_UnmapBuffer)(GLenum target);
static GLboolean APIENTRY PT_UnmapBuffer(GLenum target)
{
	GLboolean r;
	PT_Upload(PTU_UNMAP, 0);
	PT_CALL("glUnmapBuffer", r = pt_real_UnmapBuffer(target));
	return r;
}
static void (APIENTRY *pt_real_CopyBufferSubData)(GLenum readtarget, GLenum writetarget, GLintptr readoffset, GLintptr writeoffset, GLsizeiptr size);
static void APIENTRY PT_CopyBufferSubData(GLenum readtarget, GLenum writetarget, GLintptr readoffset, GLintptr writeoffset, GLsizeiptr size)
{
	PT_Upload(PTU_COPYBUFFER, size / 1e6);
	PT_CALL("glCopyBufferSubData", pt_real_CopyBufferSubData(readtarget, writetarget, readoffset, writeoffset, size));
}
static void (APIENTRY *pt_real_BufferStorage)(GLenum target, GLsizeiptr size, const GLvoid *data, GLbitfield flags);
static void APIENTRY PT_BufferStorage(GLenum target, GLsizeiptr size, const GLvoid *data, GLbitfield flags)
{
	PT_Upload(PTU_BUFFERSTORAGE, data ? size / 1e6 : 0);
	PT_CALL("glBufferStorage", pt_real_BufferStorage(target, size, data, flags));
}
static void (APIENTRY *pt_real_TexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
static void APIENTRY PT_TexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	PT_Upload(PTU_TEXIMAGE, pixels ? PT_UploadMB(format, type, width, height, 1) : 0);
	PT_CALL("glTexImage2D", pt_real_TexImage2D(target, level, internalformat, width, height, border, format, type, pixels));
}
static void (APIENTRY *pt_real_TexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels);
static void APIENTRY PT_TexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels)
{
	PT_Upload(PTU_TEXSUBIMAGE, PT_UploadMB(format, type, width, height, 1));
	PT_CALL("glTexSubImage2D", pt_real_TexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels));
}
static void (APIENTRY *pt_real_TexImage3D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
static void APIENTRY PT_TexImage3D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	PT_Upload(PTU_TEXIMAGE, pixels ? PT_UploadMB(format, type, width, height, depth) : 0);
	PT_CALL("glTexImage3D", pt_real_TexImage3D(target, level, internalformat, width, height, depth, border, format, type, pixels));
}
static void (APIENTRY *pt_real_TexSubImage3D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels);
static void APIENTRY PT_TexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels)
{
	PT_Upload(PTU_TEXSUBIMAGE, PT_UploadMB(format, type, width, height, depth));
	PT_CALL("glTexSubImage3D", pt_real_TexSubImage3D(target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels));
}
static void (APIENTRY *pt_real_CompressedTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data);
static void APIENTRY PT_CompressedTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data)
{
	PT_Upload(PTU_COMPRESSED, data ? imageSize / 1e6 : 0);
	PT_CALL("glCompressedTexImage2D", pt_real_CompressedTexImage2D(target, level, internalformat, width, height, border, imageSize, data));
}
static void (APIENTRY *pt_real_CompressedTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void *data);
static void APIENTRY PT_CompressedTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void *data)
{
	PT_Upload(PTU_COMPRESSED, imageSize / 1e6);
	PT_CALL("glCompressedTexSubImage2D", pt_real_CompressedTexSubImage2D(target, level, xoffset, yoffset, width, height, format, imageSize, data));
}
static void (APIENTRY *pt_real_CompressedTexImage3D)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *data);
static void APIENTRY PT_CompressedTexImage3D(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *data)
{
	PT_Upload(PTU_COMPRESSED, data ? imageSize / 1e6 : 0);
	PT_CALL("glCompressedTexImage3D", pt_real_CompressedTexImage3D(target, level, internalformat, width, height, depth, border, imageSize, data));
}
static void (APIENTRY *pt_real_CompressedTexSubImage3D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void *data);
static void APIENTRY PT_CompressedTexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void *data)
{
	PT_Upload(PTU_COMPRESSED, imageSize / 1e6);
	PT_CALL("glCompressedTexSubImage3D", pt_real_CompressedTexSubImage3D(target, level, xoffset, yoffset, zoffset, width, height, depth, format, imageSize, data));
}
static void (APIENTRY *pt_real_TexStorage2D)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height);
static void APIENTRY PT_TexStorage2D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height)
{
	PT_Upload(PTU_TEXSTORAGE, 0);
	PT_CALL("glTexStorage2D", pt_real_TexStorage2D(target, levels, internalformat, width, height));
}
static void (APIENTRY *pt_real_TexStorage3D)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth);
static void APIENTRY PT_TexStorage3D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth)
{
	PT_Upload(PTU_TEXSTORAGE, 0);
	PT_CALL("glTexStorage3D", pt_real_TexStorage3D(target, levels, internalformat, width, height, depth));
}
static void (APIENTRY *pt_real_GenerateMipmap)(GLenum target);
static void APIENTRY PT_GenerateMipmap(GLenum target)
{
	PT_Upload(PTU_MIPMAP, 0);
	PT_CALL("glGenerateMipmap", pt_real_GenerateMipmap(target));
}
//the persistent streams (gl_backend.c): their explicit flushes, and the fence waits that did wait (the GPU still on the segment)
static void (APIENTRY *pt_real_FlushMappedBufferRange)(GLenum target, GLintptr offset, GLsizeiptr length);
static void APIENTRY PT_FlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length)
{
	PT_Upload(PTU_FLUSHMAPPED, length / 1e6);
	PT_CALL("glFlushMappedBufferRange", pt_real_FlushMappedBufferRange(target, offset, length));
}
static GLenum (APIENTRY *pt_real_StreamClientWaitSync)(GLsync sync, GLbitfield flags, unsigned long long timeout);
static GLenum APIENTRY PT_StreamClientWaitSync(GLsync sync, GLbitfield flags, unsigned long long timeout)
{
	GLenum r;
	PT_CALL("glClientWaitSync", r = pt_real_StreamClientWaitSync(sync, flags, timeout));
	if (r == 0x911C/*GL_CONDITION_SATISFIED: it waited*/)
		PT_Upload(PTU_FENCEWAIT, 0);
	return r;
}
//only ANGLE's counters around them (r_passtrace_angle): the draw and read buffer choices
static void (APIENTRY *pt_real_DrawBuffers)(GLsizei n, GLsizei *ids);
static void APIENTRY PT_DrawBuffers(GLsizei n, GLsizei *ids)
{
	PT_CALL("glDrawBuffers", pt_real_DrawBuffers(n, ids));
}
static void (APIENTRY *pt_real_ReadBuffer)(GLenum mode);
static void APIENTRY PT_ReadBuffer(GLenum mode)
{
	PT_CALL("glReadBuffer", pt_real_ReadBuffer(mode));
}

typedef struct
{
	void	**slot;
	void	**real;
	void	*hook;
} pthook_t;
#define PT_HOOK(q, n) {(void **)&q, (void **)&pt_real_##n, (void *)PT_##n}
static pthook_t pt_hooks[] =
{
	PT_HOOK(qglBindFramebufferEXT, BindFramebuffer), PT_HOOK(qglViewport, Viewport), PT_HOOK(qglScissor, Scissor),
	PT_HOOK(qglEnable, Enable), PT_HOOK(qglDisable, Disable), PT_HOOK(qglDepthMask, DepthMask), PT_HOOK(qglColorMask, ColorMask),
	PT_HOOK(qglClear, Clear), PT_HOOK(qglInvalidateFramebuffer, InvalidateFramebuffer), PT_HOOK(qglDiscardFramebufferEXT, DiscardFramebuffer),
	PT_HOOK(qglFramebufferTexture2DEXT, FramebufferTexture2D), PT_HOOK(qglFramebufferRenderbufferEXT, FramebufferRenderbuffer),
	PT_HOOK(qglFramebufferTexture2DMultisample, FramebufferTexture2DMultisample), PT_HOOK(qglDeleteFramebuffersEXT, DeleteFramebuffers),
	PT_HOOK(qglBlitFramebufferEXT, BlitFramebuffer), PT_HOOK(qglCopyTexSubImage2D, CopyTexSubImage2D), PT_HOOK(qglCopyTexImage2D, CopyTexImage2D),
	PT_HOOK(qglCopyImageSubData, CopyImageSubData), PT_HOOK(qglReadPixels, ReadPixels), PT_HOOK(qglDrawElements, DrawElements),
	PT_HOOK(qglDrawRangeElements, DrawRangeElements), PT_HOOK(qglDrawArrays, DrawArrays), PT_HOOK(qglDrawElementsInstanced, DrawElementsInstanced),
	PT_HOOK(qglMultiDrawElements, MultiDrawElements), PT_HOOK(qglMultiDrawElementsIndirect, MultiDrawElementsIndirect),
	PT_HOOK(qglBufferDataARB, BufferData), PT_HOOK(qglBufferSubDataARB, BufferSubData), PT_HOOK(qglMapBufferRange, MapBufferRange),
	PT_HOOK(qglMapBufferARB, MapBuffer), PT_HOOK(qglUnmapBufferARB, UnmapBuffer), PT_HOOK(qglCopyBufferSubData, CopyBufferSubData),
	PT_HOOK(qglBufferStorage, BufferStorage), PT_HOOK(qglTexImage2D, TexImage2D), PT_HOOK(qglTexSubImage2D, TexSubImage2D),
	PT_HOOK(qglTexImage3D, TexImage3D), PT_HOOK(qglTexSubImage3D, TexSubImage3D), PT_HOOK(qglCompressedTexImage2D, CompressedTexImage2D),
	PT_HOOK(qglCompressedTexSubImage2D, CompressedTexSubImage2D), PT_HOOK(qglCompressedTexImage3D, CompressedTexImage3D),
	PT_HOOK(qglCompressedTexSubImage3D, CompressedTexSubImage3D), PT_HOOK(qglTexStorage2D, TexStorage2D), PT_HOOK(qglTexStorage3D, TexStorage3D),
	PT_HOOK(qglGenerateMipmap, GenerateMipmap), PT_HOOK(qglDrawBuffers, DrawBuffers), PT_HOOK(qglReadBuffer, ReadBuffer),
	PT_HOOK(qglFlushMappedBufferRange, FlushMappedBufferRange), PT_HOOK(qglStreamClientWaitSync, StreamClientWaitSync),
};
static qboolean pt_hooked[countof(pt_hooks)];

static void PT_HookAll(void)
{
	size_t i;
	for (i = 0; i < countof(pt_hooks); i++)
	{
		pt_hooked[i] = false;
		if (!*pt_hooks[i].slot || *pt_hooks[i].slot == pt_hooks[i].hook)
			continue;
		if (*pt_hooks[i].slot == (void *)GL_DrawRangeElementsEmul)
			continue;	//(GLES: glDrawElements under it, counted there; counted here as well it was a draw before the deferred clear
						//the backend's hook on glDrawElements gives first: a LOAD that is not)
		*pt_hooks[i].real = *pt_hooks[i].slot;
		*pt_hooks[i].slot = pt_hooks[i].hook;
		pt_hooked[i] = true;
	}
}

static void PT_UnhookAll(void)
{
	size_t i;
	for (i = 0; i < countof(pt_hooks); i++)
	{
		if (pt_hooked[i] && *pt_hooks[i].slot == pt_hooks[i].hook)
			*pt_hooks[i].slot = *pt_hooks[i].real;
		pt_hooked[i] = false;
	}
}

static void PT_ResetFrame(void)
{
	ptfb_t *win;
	PT_TextClear(&pt_frametext);
	pt_framepasses = pt_frameloads = pt_framecolorloads = pt_framedepthloads = 0;
	pt_frameloadmb = pt_framestoremb = pt_framecopymb = 0;
	memset(pt_frameuploads, 0, sizeof(pt_frameuploads));
	memset(pt_frameuploadmb, 0, sizeof(pt_frameuploadmb));
	pt_frameanglepasses = 0;
	//the window keeps nothing from the frame before
	win = PT_Lookup(0);
	win->invalid[PT_C0] = win->invalid[PT_DS] = true;
}

static void PT_ResetWindow(void)
{
	pt_win.frames = 0;
	pt_win.minpasses = pt_win.maxpasses = pt_win.minloads = pt_win.maxloads = pt_win.maxcolorloads = pt_win.maxdepthloads = 0;
	pt_win.loadmb = pt_win.storemb = pt_win.copymb = 0;
	memset(pt_win.uploads, 0, sizeof(pt_win.uploads));
	memset(pt_win.maxuploads, 0, sizeof(pt_win.maxuploads));
	memset(pt_win.uploadmb, 0, sizeof(pt_win.uploadmb));
	pt_win.worstloads = -1;
	pt_win.mostpasses = -1;
	PT_TextClear(&pt_win.worsttext);
	PT_TextClear(&pt_win.lasttext);
	PT_TextClear(&pt_win.mosttext);
}

//a line a print: the console cuts a long print (hundreds of passes)
static void PT_PrintLines(const char *header, const pttext_t *text)
{
	char line[1024];
	const char *s = text->data ? text->data : "";
	Con_Printf("%s\n", header);
	while (*s)
	{
		const char *end = strchr(s, '\n');
		size_t len = end ? (size_t)(end - s) : strlen(s);
		Q_strncpyz(line, s, min(len + 1, sizeof(line)));
		Con_Printf("%s\n", line);
		s += len + (end ? 1 : 0);
	}
	if (text->cut)
		Con_Printf("  (the listing was cut at %u MB)\n", PT_TEXTMAX >> 20);
}

static void PT_Report(void)
{
	char line[2048];
	size_t c;
	int k;
	qboolean first;
	Q_snprintfz(line, sizeof(line), "Render passes (r_passtrace, %i frames): %i..%i passes a frame, %i..%i LOAD a frame (color %i, depth/stencil %i at most), %.1f MB loaded, %.1f MB stored, %.1f MB copied a frame (the attachments' formats)",
		pt_win.frames, pt_win.minpasses, pt_win.maxpasses, pt_win.minloads, pt_win.maxloads, pt_win.maxcolorloads, pt_win.maxdepthloads,
		pt_win.loadmb / pt_win.frames, pt_win.storemb / pt_win.frames, pt_win.copymb / pt_win.frames);
	if (pt_angleon)
	{
		first = true;
		Q_strncatz(line, " | ANGLE a frame (mean, highest):", sizeof(line));
		for (c = 0; c < countof(pt_angle); c++)
		{
			if (pt_angle[c].index < 0)
				continue;
			Q_strncatz(line, va("%s %s %.1f %llu", first ? "" : ",", pt_angle[c].name, (double)pt_angle[c].sum / pt_win.frames, pt_angle[c].max), sizeof(line));
			first = false;
			pt_angle[c].sum = pt_angle[c].max = 0;
		}
	}
	Con_Printf("%s\n", line);
	Q_strncpyz(line, "Uploads a frame (r_passtrace; mean calls, MB, most calls):", sizeof(line));
	first = true;
	for (k = 0; k < PTU_NUM; k++)
	{
		if (!pt_win.uploads[k])
			continue;
		Q_strncatz(line, va("%s %s %.1f %.3f MB (%i)", first ? "" : ",", pt_uploadname[k], (double)pt_win.uploads[k] / pt_win.frames,
			pt_win.uploadmb[k] / pt_win.frames, pt_win.maxuploads[k]), sizeof(line));
		first = false;
	}
	if (first)
		Q_strncatz(line, " none", sizeof(line));
	Con_Printf("%s\n", line);
	if (pt_numsites)
	{	//the busiest call sites, most calls first
		int i, j, shown;
		Q_strncpyz(line, "Upload sites (calls, MB a frame; module+offset):", sizeof(line));
		for (shown = 0; shown < 10 && shown < pt_numsites; shown++)
		{
			const char *mod = "?";
			unsigned long ofs = (unsigned long)(quintptr_t)pt_sites[shown].site;
			for (j = shown, i = shown+1; i < pt_numsites; i++)
				if (pt_sites[i].calls > pt_sites[j].calls)
					j = i;
			if (j != shown)
			{
				int k = pt_sites[shown].kind, c = pt_sites[shown].calls;
				void *st = pt_sites[shown].site;
				double m = pt_sites[shown].mb;
				pt_sites[shown] = pt_sites[j];
				pt_sites[j].kind = k, pt_sites[j].site = st, pt_sites[j].calls = c, pt_sites[j].mb = m;
			}
#ifdef PT_HAVE_DLADDR
			{
				Dl_info info;
				if (pt_sites[shown].site && dladdr(pt_sites[shown].site, &info) && info.dli_fname)
				{
					mod = strrchr(info.dli_fname, '/') ? strrchr(info.dli_fname, '/')+1 : info.dli_fname;
					ofs = (unsigned long)((qbyte*)pt_sites[shown].site - (qbyte*)info.dli_fbase);
				}
			}
#endif
			Q_strncatz(line, va("%s %s %s+0x%lx %.1f %.3f", shown ? "," : "", pt_uploadname[pt_sites[shown].kind], mod, ofs,
				(double)pt_sites[shown].calls / pt_win.frames, pt_sites[shown].mb / pt_win.frames), sizeof(line));
		}
		Con_Printf("%s\n", line);
	}
	pt_numsites = 0;
	if (pt_win.maxloads > 0)
		PT_PrintLines("the passes of the frame with the most LOADs:", &pt_win.worsttext);
	else if (pt_win.maxpasses != pt_win.minpasses && !pt_anglecalls)
		PT_PrintLines(va("the passes of the frame with the most passes (%i, others %i):", pt_win.maxpasses, pt_win.minpasses), &pt_win.mosttext);
	else if (pt_win.maxpasses != pt_lastreportedpasses || pt_anglecalls)
		PT_PrintLines("the passes of a frame:", &pt_win.lasttext);
	pt_lastreportedpasses = pt_win.maxpasses;
}

static void PT_Begin(void)
{
	GLint fb = 0;
	memset(pt_fbs, 0, sizeof(pt_fbs));
	memset(&pt_pass, 0, sizeof(pt_pass));
	qglGetIntegerv(0x8CA6/*GL_DRAW_FRAMEBUFFER_BINDING*/, &fb);
	pt_drawfb = pt_readfb = fb;
	pt_vpw = pt_vph = 0;
	pt_scissoron = false;
	pt_depthmask = pt_colormask = true;
	PT_ResetWindow();
	pt_numsites = 0;
	pt_lastreportedpasses = -1;
	PT_InitAngle();
	pt_anglecalls = pt_angleon && r_passtrace_angle.ival;
	PT_ResetFrame();
	//under the backend's own hooks (the deferred clears): its pending clear is issued, and counted, before the draw
	if (GLBE_RemoveTileHooks())
	{
		PT_HookAll();
		GLBE_InstallTileHooks();
	}
	else
		PT_HookAll();
	pt_installed = true;
}

//GL_Init: a new context, the qgl pointers loaded anew
static void PT_ContextReset(void *(*getglfunction)(char *name))
{
	static qboolean registered;
	if (!registered)
	{
		registered = true;
		Cvar_Register(&r_passtrace, "GL Renderer Options");
		Cvar_Register(&r_passtrace_angle, "GL Renderer Options");
		Cvar_Register(&r_anglecounters, "GL Renderer Options");
	}
	pt_getgl = getglfunction;
	pt_getrenderbufferparameteriv = NULL;
	pt_installed = false;
	pt_anglecalls = false;
	pt_angleon = false;
	memset(pt_hooked, 0, sizeof(pt_hooked));
	pt_perfloaded = pt_perfok = pt_monitoron = false;	//(the old context's monitor went with it)
	pt_allsetup = false;
	pt_numallcounters = 0;
	pt_allframes = 0;
}

//GLVID_SwapBuffers, right before the swap: the frame's last pass ends, every r_passtrace frames the report; the hooks
//go in and out with the cvar between frames; r_anglecounters reads ANGLE's counters here too
void GL_PassTrace_EndFrame(void)
{
	qboolean readangle = (pt_installed && pt_angleon) || (r_anglecounters.ival > 0 && pt_allsetup && pt_numallcounters);
	int k;
	if (pt_installed)
	{
		PT_EndPass("swap");
		if (pt_anglecalls)
		{
			PT_AngleCall("the swap", false);
			PT_Append("  ANGLE began %lld render passes in this frame's calls, the trace %i\n", pt_frameanglepasses, pt_framepasses);
		}
	}
	if (readangle && PT_PerfRead(0))
	{
		if (pt_installed && pt_angleon)
			PT_ReadAngle();
		if (r_anglecounters.ival > 0 && pt_numallcounters)
			PT_AllCounters();
	}
	if (pt_installed)
	{
		if (pt_win.frames == 0)
		{
			pt_win.minpasses = pt_win.maxpasses = pt_framepasses;
			pt_win.minloads = pt_win.maxloads = pt_frameloads;
		}
		pt_win.frames++;
		pt_win.minpasses = min(pt_win.minpasses, pt_framepasses);
		pt_win.maxpasses = max(pt_win.maxpasses, pt_framepasses);
		pt_win.minloads = min(pt_win.minloads, pt_frameloads);
		pt_win.maxloads = max(pt_win.maxloads, pt_frameloads);
		pt_win.maxcolorloads = max(pt_win.maxcolorloads, pt_framecolorloads);
		pt_win.maxdepthloads = max(pt_win.maxdepthloads, pt_framedepthloads);
		pt_win.loadmb += pt_frameloadmb;
		pt_win.storemb += pt_framestoremb;
		pt_win.copymb += pt_framecopymb;
		for (k = 0; k < PTU_NUM; k++)
		{
			pt_win.uploads[k] += pt_frameuploads[k];
			pt_win.uploadmb[k] += pt_frameuploadmb[k];
			pt_win.maxuploads[k] = max(pt_win.maxuploads[k], pt_frameuploads[k]);
		}
		if (pt_frameloads > pt_win.worstloads)
		{
			pt_win.worstloads = pt_frameloads;
			PT_TextCopy(&pt_win.worsttext, &pt_frametext);
		}
		PT_TextCopy(&pt_win.lasttext, &pt_frametext);
		if (pt_framepasses > pt_win.mostpasses)
		{
			pt_win.mostpasses = pt_framepasses;
			PT_TextCopy(&pt_win.mosttext, &pt_frametext);
		}
		if (pt_win.frames >= r_passtrace.ival)
		{
			PT_Report();
			PT_ResetWindow();
		}
		PT_ResetFrame();
		//r_passtrace_angle in or out between frames (the hooks are the same)
		if (pt_anglecalls != (pt_angleon && r_passtrace_angle.ival))
		{
			pt_anglecalls = pt_angleon && r_passtrace_angle.ival;
			pt_anglecallhave = false;
		}
	}
	if ((r_passtrace.ival > 0) != pt_installed)
	{
		if (r_passtrace.ival > 0)
			PT_Begin();
		else
		{
			qboolean tilehooks = GLBE_RemoveTileHooks();
			PT_UnhookAll();
			if (tilehooks)
				GLBE_InstallTileHooks();
			pt_installed = false;
			pt_anglecalls = false;
			pt_angleon = false;
			PT_TextFree(&pt_frametext);
			PT_TextFree(&pt_win.worsttext);
			PT_TextFree(&pt_win.lasttext);
			PT_TextFree(&pt_win.mosttext);
		}
	}
	if (r_anglecounters.ival > 0 && !pt_allsetup)
		PT_InitAllCounters();
	else if (r_anglecounters.ival <= 0 && pt_allsetup)
	{
		pt_allsetup = false;
		pt_numallcounters = 0;
		pt_allframes = 0;
	}
	//the monitor runs while something reads it (ANGLE updates the counters only then)
	if (pt_monitoron && !pt_angleon && !pt_allsetup)
	{
		if (pt_perfend)
			pt_perfend(0);
		while (qglGetError() != GL_NO_ERROR)
			;
		pt_monitoron = false;
	}
}

#else
void GL_PassTrace_EndFrame(void)
{
}
#endif
