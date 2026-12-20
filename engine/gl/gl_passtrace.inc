/*
==============================================================================================

r_passtrace N: the render passes a tile based GPU runs for a frame's GL calls, on the phone and with any driver

While it is on, the qgl entry points of the GLES renderer are the tracer's, which count what each pass loads into the
tiles and stores from them: a pass begins with the first draw or clear after a framebuffer is bound; an attachment
its framebuffer does not clear (whole, before any draw) and that was not invalidated since its last pass is loaded;
the pass ends at the next bind of another framebuffer, a blit, a copy, a read back or the swap. That is what a
tiler's driver has to do for those calls (the counting of the desktop stand's tracer); a driver may do worse, never
better. Under ANGLE the report also has ANGLE's own counters of the frame (GL_AMD_performance_monitor: its render
passes, attachment loads and stores, unresolves of its emulated multisampled render-to-texture).

Every N frames one line in the console (and so the log): the passes and loads of a frame (lowest..highest over the N
frames), then the passes of the frame with the most loads when there were any, or when the frame's passes changed
since the last report. 0: the qgl pointers are the renderer's own again, nothing is counted. GL calls of other
threads pass through.

Included by gl_vidcommon.c, where the qgl pointers live; GL_Init (a new context) drops the hooks, the next swap puts
them back (GL_PassTrace_EndFrame, from GLVID_SwapBuffers).

==============================================================================================
*/

#if defined(GLQUAKE) && !defined(GL_STATIC)

static cvar_t r_passtrace = CVARD("r_passtrace", "0", "Every N frames one line in the console: the render passes a tile based GPU runs for a frame and what each loads and stores (counted from the GL calls, any driver; under ANGLE also ANGLE's own counters of the frame). 0 off.");

static void *(*pt_getgl)(char *name);	//GL_Init's, for ANGLE's performance monitor

enum {PT_C0, PT_C1, PT_C2, PT_DS, PT_NUM};
static const char *pt_attname[PT_NUM] = {"c0", "c1", "c2", "ds"};

#define PT_MAXFB 1024
typedef struct
{
	GLuint		id;
	qboolean	known;
	qboolean	present[PT_NUM];
	qboolean	invalid[PT_NUM];	//invalidated (or never drawn) since its last pass: the next one need not load it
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

#define PT_TEXT 16384
static char		pt_frametext[PT_TEXT];
static size_t	pt_framelen;
static int		pt_framepasses, pt_frameloads, pt_framecolorloads, pt_framedepthloads;
static double	pt_frameloadmb, pt_framestoremb;

static struct
{
	int		frames;
	int		minpasses, maxpasses, minloads, maxloads, maxcolorloads, maxdepthloads;
	double	loadmb, storemb;
	int		worstloads;
	char	worsttext[PT_TEXT];
	char	lasttext[PT_TEXT];
} pt_win;
static int pt_lastreportedpasses = -1;

static qboolean PT_Ours(void)
{
	return Sys_IsMainThread();
}

static void PT_Append(const char *fmt, ...)
{
	va_list argptr;
	int n;
	if (pt_framelen >= PT_TEXT - 1)
		return;
	va_start(argptr, fmt);
	n = vsnprintf(pt_frametext + pt_framelen, PT_TEXT - pt_framelen, fmt, argptr);
	va_end(argptr);
	if (n > 0)
		pt_framelen = min(pt_framelen + n, PT_TEXT - 1);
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
	if (id == 0)
	{
		//the window: colour and depth/stencil, nothing of it kept from the frame before
		fb->present[PT_C0] = fb->present[PT_DS] = true;
		fb->invalid[PT_C0] = fb->invalid[PT_DS] = true;
		fb->stencil = true;
	}
	else if (id == pt_drawfb && qglGetFramebufferAttachmentParameteriv)
	{
		//made before the tracer started: what is attached, asked once (it is bound now)
		static const GLenum points[PT_NUM] = {0x8CE0, 0x8CE1, 0x8CE2, 0x8D00/*depth*/};
		for (i = 0; i < PT_NUM; i++)
		{
			GLint type = 0;
			qglGetFramebufferAttachmentParameteriv(0x8CA9/*GL_DRAW_FRAMEBUFFER*/, points[i], 0x8CD0/*OBJECT_TYPE*/, &type);
			if (i == PT_DS)
			{
				GLint stype = 0;
				qglGetFramebufferAttachmentParameteriv(0x8CA9, 0x8D20/*stencil*/, 0x8CD0, &stype);
				fb->stencil = stype != 0;
				type |= stype;
			}
			fb->present[i] = type != 0;
		}
	}
	return fb;
}

static void PT_EndPass(const char *why)
{
	ptfb_t *fb;
	double mb;
	int i;
	if (!pt_pass.live)
		return;
	pt_pass.live = false;
	if (!pt_pass.draws && !pt_pass.touched)
		return;
	fb = PT_Lookup(pt_pass.fb);
	mb = (double)pt_pass.w * pt_pass.h * 4 / 1e6;	//(4 bytes a pixel assumed)
	PT_Append("  fbo %u %ix%i draws %i", pt_pass.fb, pt_pass.w, pt_pass.h, pt_pass.draws);
	for (i = 0; i < PT_NUM; i++)
	{
		if (!fb->present[i])
			continue;
		if (pt_pass.load[i])
		{
			PT_Append(" LOAD-%s", pt_attname[i]);
			pt_frameloads++;
			if (i == PT_DS)
				pt_framedepthloads++;
			else
				pt_framecolorloads++;
			pt_frameloadmb += mb;
		}
		if (pt_pass.store[i])
		{
			PT_Append(" store-%s", pt_attname[i]);
			pt_framestoremb += mb;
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

//==========================================================================
//ANGLE's counters of the frame (GL_AMD_performance_monitor)
//==========================================================================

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
static qboolean pt_angleon;
static void (APIENTRY *pt_perfdata)(GLuint monitor, GLenum pname, GLsizei size, GLuint *data, GLint *written);
static unsigned char *pt_perfresults;
static size_t pt_perfresultsize;

static void PT_InitAngle(void)
{
	void (APIENTRY *counters)(GLuint group, GLint *num, GLint *maxactive, GLsizei size, GLuint *ids);
	void (APIENTRY *counterstring)(GLuint group, GLuint counter, GLsizei size, GLsizei *length, char *name);
	void (APIENTRY *begin)(GLuint monitor);
	GLint num = 0, maxactive = 0, i;
	GLuint *ids;
	size_t c;

	pt_angleon = false;
	if (!gl_config.angle || !pt_getgl)
		return;
	counters = pt_getgl("glGetPerfMonitorCountersAMD");
	counterstring = pt_getgl("glGetPerfMonitorCounterStringAMD");
	begin = pt_getgl("glBeginPerfMonitorAMD");
	pt_perfdata = pt_getgl("glGetPerfMonitorCounterDataAMD");
	if (!counters || !counterstring || !begin || !pt_perfdata)
		return;
	//ANGLE: one group ("vulkan"), monitor 0 only; it keeps the counters up to date while a monitor is begun
	counters(0, &num, &maxactive, 0, NULL);
	if (num <= 0 || num > 1024)
		return;
	ids = Z_Malloc(sizeof(*ids) * num);
	counters(0, &num, &maxactive, num, ids);
	for (c = 0; c < countof(pt_angle); c++)
	{
		pt_angle[c].index = -1;
		pt_angle[c].last = pt_angle[c].sum = pt_angle[c].max = 0;
		pt_angle[c].havelast = false;
	}
	for (i = 0; i < num; i++)
	{
		char name[96] = {0};
		GLsizei length = 0;
		counterstring(0, ids[i], sizeof(name) - 1, &length, name);
		for (c = 0; c < countof(pt_angle); c++)
			if (!strcmp(pt_angle[c].name, name))
				pt_angle[c].index = ids[i];
	}
	Z_Free(ids);
	begin(0);
	while (qglGetError() != GL_NO_ERROR)
		;
	pt_angleon = true;
}

static void PT_ReadAngle(void)
{
	GLuint size = 0;
	GLint written = 0;
	int count, i;
	size_t c;
	struct triplet_s {unsigned int group, counter; unsigned long long value;} *t;

	pt_perfdata(0, 0x8BC5/*GL_PERFMON_RESULT_SIZE_AMD*/, sizeof(size), &size, &written);
	if (size == 0 || size > (1u << 20))
		return;
	if (pt_perfresultsize < size)
	{
		Z_Free(pt_perfresults);
		pt_perfresults = Z_Malloc(size);
		pt_perfresultsize = size;
	}
	written = 0;
	pt_perfdata(0, 0x8BC6/*GL_PERFMON_RESULT_AMD*/, size, (GLuint *)pt_perfresults, &written);
	t = (struct triplet_s *)pt_perfresults;
	count = written > 0 ? (int)(written / sizeof(*t)) : 0;
	for (i = 0; i < count; i++)
	{
		for (c = 0; c < countof(pt_angle); c++)
		{
			ptangle_t *a = &pt_angle[c];
			unsigned long long frame;
			qboolean first;
			if (t[i].group != 0 || a->index != (int)t[i].counter)
				continue;
			frame = a->perframe ? t[i].value : (a->havelast ? t[i].value - a->last : 0);
			a->last = t[i].value;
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
	pt_real_BindFramebuffer(target, id);
	if (PT_Ours() && target != 0x8CA8)
		PT_Lookup(id);
}
static void (APIENTRY *pt_real_Viewport)(GLint x, GLint y, GLsizei w, GLsizei h);
static void APIENTRY PT_Viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
	if (PT_Ours())
	{
		pt_vpw = w;
		pt_vph = h;
	}
	pt_real_Viewport(x, y, w, h);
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
	pt_real_Scissor(x, y, w, h);
}
static void (APIENTRY *pt_real_Enable)(GLenum cap);
static void APIENTRY PT_Enable(GLenum cap)
{
	if (cap == GL_SCISSOR_TEST && PT_Ours())
		pt_scissoron = true;
	pt_real_Enable(cap);
}
static void (APIENTRY *pt_real_Disable)(GLenum cap);
static void APIENTRY PT_Disable(GLenum cap)
{
	if (cap == GL_SCISSOR_TEST && PT_Ours())
		pt_scissoron = false;
	pt_real_Disable(cap);
}
static void (APIENTRY *pt_real_DepthMask)(GLboolean flag);
static void APIENTRY PT_DepthMask(GLboolean flag)
{
	if (PT_Ours())
		pt_depthmask = flag != GL_FALSE;
	pt_real_DepthMask(flag);
}
static void (APIENTRY *pt_real_ColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
static void APIENTRY PT_ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
	if (PT_Ours())
		pt_colormask = r && g && b && a;
	pt_real_ColorMask(r, g, b, a);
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
	pt_real_Clear(mask);
}
static void (APIENTRY *pt_real_InvalidateFramebuffer)(GLenum target, GLsizei n, const GLenum *a);
static void APIENTRY PT_InvalidateFramebuffer(GLenum target, GLsizei n, const GLenum *a)
{
	PT_Invalidate(target, n, a);
	pt_real_InvalidateFramebuffer(target, n, a);
}
static void (APIENTRY *pt_real_DiscardFramebuffer)(GLenum target, GLsizei n, const GLenum *a);
static void APIENTRY PT_DiscardFramebuffer(GLenum target, GLsizei n, const GLenum *a)
{
	PT_Invalidate(target, n, a);
	pt_real_DiscardFramebuffer(target, n, a);
}
static void (APIENTRY *pt_real_FramebufferTexture2D)(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l);
static void APIENTRY PT_FramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l)
{
	PT_Attach(t, a);
	pt_real_FramebufferTexture2D(t, a, tt, tex, l);
}
static void (APIENTRY *pt_real_FramebufferRenderbuffer)(GLenum t, GLenum a, GLenum rt, GLuint rb);
static void APIENTRY PT_FramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb)
{
	PT_Attach(t, a);
	pt_real_FramebufferRenderbuffer(t, a, rt, rb);
}
static void (APIENTRY *pt_real_FramebufferTexture2DMultisample)(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l, GLsizei s);
static void APIENTRY PT_FramebufferTexture2DMultisample(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l, GLsizei s)
{
	PT_Attach(t, a);
	pt_real_FramebufferTexture2DMultisample(t, a, tt, tex, l, s);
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
	pt_real_DeleteFramebuffers(n, ids);
}
static void (APIENTRY *pt_real_BlitFramebuffer)(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum q);
static void APIENTRY PT_BlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum q)
{
	if (PT_Ours())
	{
		PT_EndPass("BLIT");
		PT_Append("  BLIT fbo %u -> %u\n", pt_readfb, pt_drawfb);
	}
	pt_real_BlitFramebuffer(a, b, c, d, e, f, g, h, m, q);
}
static void (APIENTRY *pt_real_CopyTexSubImage2D)(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h);
static void APIENTRY PT_CopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h)
{
	PT_End("COPYTEX");
	pt_real_CopyTexSubImage2D(t, l, xo, yo, x, y, w, h);
}
static void (APIENTRY *pt_real_CopyTexImage2D)(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b);
static void APIENTRY PT_CopyTexImage2D(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b)
{
	PT_End("COPYTEX");
	pt_real_CopyTexImage2D(t, l, f, x, y, w, h, b);
}
static void (APIENTRY *pt_real_CopyImageSubData)(GLuint a, GLenum b, GLint c, GLint d, GLint e, GLint f, GLuint g, GLenum h, GLint i, GLint j, GLint k, GLint l, GLsizei m, GLsizei n, GLsizei o);
static void APIENTRY PT_CopyImageSubData(GLuint a, GLenum b, GLint c, GLint d, GLint e, GLint f, GLuint g, GLenum h, GLint i, GLint j, GLint k, GLint l, GLsizei m, GLsizei n, GLsizei o)
{
	PT_End("COPYIMG");
	pt_real_CopyImageSubData(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o);
}
static void (APIENTRY *pt_real_ReadPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, GLvoid *p);
static void APIENTRY PT_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, GLvoid *p)
{
	PT_End("READPIXELS");
	pt_real_ReadPixels(x, y, w, h, f, t, p);
}
static void (APIENTRY *pt_real_DrawElements)(GLenum m, GLsizei n, GLenum t, const GLvoid *i);
static void APIENTRY PT_DrawElements(GLenum m, GLsizei n, GLenum t, const GLvoid *i)
{
	PT_Draw();
	pt_real_DrawElements(m, n, t, i);
}
static void (APIENTRY *pt_real_DrawRangeElements)(GLenum m, GLuint s, GLuint e, GLsizei n, GLenum t, const GLvoid *i);
static void APIENTRY PT_DrawRangeElements(GLenum m, GLuint s, GLuint e, GLsizei n, GLenum t, const GLvoid *i)
{
	PT_Draw();
	pt_real_DrawRangeElements(m, s, e, n, t, i);
}
static void (APIENTRY *pt_real_DrawArrays)(GLenum m, GLint f, GLsizei n);
static void APIENTRY PT_DrawArrays(GLenum m, GLint f, GLsizei n)
{
	PT_Draw();
	pt_real_DrawArrays(m, f, n);
}
static void (APIENTRY *pt_real_DrawElementsInstanced)(GLenum m, GLsizei n, GLenum t, const GLvoid *i, GLsizei c);
static void APIENTRY PT_DrawElementsInstanced(GLenum m, GLsizei n, GLenum t, const GLvoid *i, GLsizei c)
{
	PT_Draw();
	pt_real_DrawElementsInstanced(m, n, t, i, c);
}
static void (APIENTRY *pt_real_MultiDrawElements)(GLenum m, const GLsizei *n, GLenum t, const GLvoid *const *i, GLsizei c);
static void APIENTRY PT_MultiDrawElements(GLenum m, const GLsizei *n, GLenum t, const GLvoid *const *i, GLsizei c)
{
	PT_Draw();
	pt_real_MultiDrawElements(m, n, t, i, c);
}
static void (APIENTRY *pt_real_MultiDrawElementsIndirect)(GLenum m, GLenum t, const void *i, GLsizei c, GLsizei s);
static void APIENTRY PT_MultiDrawElementsIndirect(GLenum m, GLenum t, const void *i, GLsizei c, GLsizei s)
{
	PT_Draw();
	pt_real_MultiDrawElementsIndirect(m, t, i, c, s);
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
	pt_framelen = 0;
	pt_frametext[0] = 0;
	pt_framepasses = pt_frameloads = pt_framecolorloads = pt_framedepthloads = 0;
	pt_frameloadmb = pt_framestoremb = 0;
	//the window keeps nothing from the frame before
	win = PT_Lookup(0);
	win->invalid[PT_C0] = win->invalid[PT_DS] = true;
}

//a line a print: the console cuts a long print (hundreds of passes)
static void PT_PrintLines(const char *text)
{
	char line[256];
	while (*text)
	{
		const char *end = strchr(text, '\n');
		size_t len = end ? (size_t)(end - text) : strlen(text);
		Q_strncpyz(line, text, min(len + 1, sizeof(line)));
		Con_Printf("%s\n", line);
		text += len + (end ? 1 : 0);
	}
}

static void PT_Report(void)
{
	char line[1024];
	size_t c;
	Q_snprintfz(line, sizeof(line), "Render passes (r_passtrace, %i frames): %i..%i passes a frame, %i..%i LOAD a frame (color %i, depth/stencil %i at most), %.1f MB loaded, %.1f MB stored a frame (4 bytes a pixel)",
		pt_win.frames, pt_win.minpasses, pt_win.maxpasses, pt_win.minloads, pt_win.maxloads, pt_win.maxcolorloads, pt_win.maxdepthloads,
		pt_win.loadmb / pt_win.frames, pt_win.storemb / pt_win.frames);
	if (pt_angleon)
	{
		qboolean first = true;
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
	if (pt_win.maxloads > 0)
	{
		Con_Printf("the passes of the frame with the most LOADs:\n");
		PT_PrintLines(pt_win.worsttext);
	}
	else if (pt_win.maxpasses != pt_lastreportedpasses)
	{
		Con_Printf("the passes of a frame:\n");
		PT_PrintLines(pt_win.lasttext);
	}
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
	memset(&pt_win, 0, sizeof(pt_win));
	pt_win.worstloads = -1;
	pt_lastreportedpasses = -1;
	PT_InitAngle();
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
	}
	pt_getgl = getglfunction;
	pt_installed = false;
	memset(pt_hooked, 0, sizeof(pt_hooked));
}

//GLVID_SwapBuffers, right before the swap: the frame's last pass ends, every r_passtrace frames the report; the hooks
//go in and out with the cvar between frames
void GL_PassTrace_EndFrame(void)
{
	if (pt_installed)
	{
		PT_EndPass("swap");
		if (pt_angleon)
			PT_ReadAngle();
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
		if (pt_frameloads > pt_win.worstloads)
		{
			pt_win.worstloads = pt_frameloads;
			Q_strncpyz(pt_win.worsttext, pt_frametext, sizeof(pt_win.worsttext));
		}
		Q_strncpyz(pt_win.lasttext, pt_frametext, sizeof(pt_win.lasttext));
		if (pt_win.frames >= r_passtrace.ival)
		{
			PT_Report();
			memset(&pt_win, 0, sizeof(pt_win));
			pt_win.worstloads = -1;
		}
		PT_ResetFrame();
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
		}
	}
}

#else
void GL_PassTrace_EndFrame(void)
{
}
#endif
