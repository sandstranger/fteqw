/*
Eternal War: Shadows of Light (Two-Teeth Productions, 2003), a game of its own on a Quake engine (TomazQuake's).
What that engine did around its data, which isn't in its progs: the story's pictures before a map, a map's fog, its night
sky, its menu's music. (Its particles, fires and lights are p_eternalwar.c's. Its builtins, message and glows are the
server's: sv.world.eternalwar. Its texture sets are image.c's tex_qual, its attack's icon sbar.c's, its brightness and
crosshairs r_2d.c's, how its models are lit gl_alias.c's.)
*/
#include "quakedef.h"
#include "shader.h"

#ifdef HAVE_LEGACY
extern particleengine_t pe_eternalwar, pe_null;
#endif

#ifdef HAVE_LEGACY
void CL_ResetFog(int ftype);
//its data's there (however it was started: as -eternalwar, or as a mod's directory)
static qboolean CLEW_IsEternalWar(void)
{
	return COM_FCheckExists("gfx/wprimary.lmp") && COM_FCheckExists("gfx/sky/nightup.tga");
}

//the story: maps/<map>/pic1.tga and on, each until a key (its engine waited for space)
static struct
{
	menu_t menu;
	int page;
	double since;
	char base[MAX_QPATH];
} ewstory;
static mpic_t *CLEW_StoryPicture(int page)
{
	const char *name = va("%s/pic%i.tga", ewstory.base, page);
	mpic_t *pic;
	if (!COM_FCheckExists(name))
		return NULL;
	pic = R2D_SafeCachePic(name);
	return (pic && R_GetShaderSizes(pic, NULL, NULL, true) > 0)?pic:NULL;
}
static void CLEW_StoryDraw(menu_t *m)
{
	mpic_t *pic = CLEW_StoryPicture(ewstory.page);
	float w = vid.width, h = vid.height;
	R2D_ImageColours(0, 0, 0, 1);
	R2D_FillBlock(0, 0, vid.width, vid.height);
	R2D_ImageColours(1, 1, 1, 1);
	if (!pic)
		return;	//(a video restart: it's back the next frame)
	//they're 4:3
	if (w*3 > h*4)
		w = h*4/3;
	else
		h = w*3/4;
	R2D_ScalePic((vid.width-w)/2, (vid.height-h)/2, w, h, pic);
}
static qboolean CLEW_StoryKey(menu_t *m, qboolean isdown, unsigned int devid, int key, int unicode)
{
	if (!isdown || realtime - ewstory.since < 0.3)
		return true;	//(the key that started the map, still held)
	if (key == K_ESCAPE || key == K_GP_START)
		Menu_Unlink(m, false);	//none of the rest
	else if (key == K_MWHEELUP || key == K_MWHEELDOWN)
		;
	else if (COM_FCheckExists(va("%s/pic%i.tga", ewstory.base, ewstory.page+1)))
	{
		ewstory.page++;
		ewstory.since = realtime;
	}
	else
		Menu_Unlink(m, false);
	return true;
}
//the map's there and is about to be seen
void CLEW_MapActive(void)
{
	if (!cl.worldmodel || cls.demoplayback || !CLEW_IsEternalWar())
		return;
	if (atoi(InfoBuf_ValueForKey(&cl.serverinfo, "deathmatch")) || atoi(InfoBuf_ValueForKey(&cl.serverinfo, "coop")))
		return;
#ifdef HAVE_SERVER
	if (sv.state != ss_active || *sv.loadgame_on_restart)
		return;	//a saved game goes on from where it was, without what led to it
#endif
	COM_StripExtension(cl.worldmodel->name, ewstory.base, sizeof(ewstory.base));
	if (!CLEW_StoryPicture(1))
		return;
	if (Menu_IsLinked(&ewstory.menu))
		Menu_Unlink(&ewstory.menu, true);
	memset(&ewstory.menu, 0, sizeof(ewstory.menu));
	ewstory.menu.drawmenu = CLEW_StoryDraw;
	ewstory.menu.keyevent = CLEW_StoryKey;
	ewstory.menu.isopaque = true;
	ewstory.page = 1;
	ewstory.since = realtime;
	Menu_Push(&ewstory.menu, false);
	if (COM_FCheckExists("sound/music/picload.wav"))
		S_LocalSound("music/picload.wav");
}

//maps/<map>/fog.txt: start, end, red, green, blue. Linear, and the sky (a box 3072 out) in it as well
#define EWSKY_DIST 3072
static qboolean ewmenumusic;	//CLEW_MenuMusic's playing
qboolean cl_eternalwar;
cvar_t *ew_brightness, *ew_bobbing, *ew_glows;
static void CLEW_Vars(void);
void CLEW_MapLoading(void)
{
	extern cvar_t r_skyfog;
	char base[MAX_QPATH], *file, *s;
	float v[5];
	int i;
	fogstate_t *f = &cl.fog[FOGTYPE_AIR];

	FTE_Show(cl_eternalwar, cl.worldmodel && CLEW_IsEternalWar());	//(the mixer's thread reads it)
	if (cl_eternalwar != (pe == &pe_eternalwar) && pe != &pe_null)
		Cvar_ForceCallback(&r_particlesystem);	//(it came or went without a video restart)
	if (!cl_eternalwar)
		return;
	CLEW_Vars();
	if (ewmenumusic)
		Media_NamedTrack(NULL, NULL);
	ewmenumusic = false;

	if (atoi(InfoBuf_ValueForKey(&cl.serverinfo, "deathmatch")) || atoi(InfoBuf_ValueForKey(&cl.serverinfo, "coop")))
		return;
	COM_StripExtension(cl.worldmodel->name, base, sizeof(base));
	file = FS_LoadMallocFile(va("%s/fog.txt", base), NULL);
	if (!file)
		return;
	for (i = 0, s = file; i < countof(v); i++)
	{
		s = COM_Parse(s);
		if (!s)
			break;
		v[i] = atof(com_token);
	}
	FS_FreeFile(file);
	if (i < countof(v) || v[1] <= v[0])
		return;
	CL_ResetFog(FOGTYPE_AIR);
	f->depthbias = v[0];
	f->density = v[1];	//(where it ends, with r_fog_linear)
	for (i = 0; i < 3; i++)
		f->colour[i] = SRGBf(bound(0, v[2+i], 1));	//(its files have up to 96, which OpenGL took as 1)
	f->alpha = 1;
	Cvar_LockFromServer(&r_skyfog, va("%g", bound(0, (EWSKY_DIST - v[0]) / (v[1] - v[0]), 1)));	//(until the next map)
}

//one of the three, while there's no game
void CLEW_MenuMusic(void)
{
	cvar_t *menu_music;
	if (cls.state != ca_disconnected || cls.demoplayback || !CLEW_IsEternalWar())
		return;
#ifdef HAVE_SERVER
	if (sv.state)
		return;
#endif
	menu_music = Cvar_FindVar("menu_music");
	if (!menu_music || !menu_music->ival || ewmenumusic)
		return;
	ewmenumusic = Media_NamedTrack(va("sound/music/music%i.wav", 1+(rand()%3)), NULL);
}
//its autoexec.cfg's last word
static void CLEW_StartMenu_f(void)
{
	if (cls.state == ca_disconnected && !Key_Dest_Has(kdm_menu))
		Cbuf_AddText("menu_main\n", RESTRICT_LOCAL);
	CLEW_MenuMusic();
}
static void CLEW_Vars(void)
{
	ew_brightness = Cvar_Get2("ew_brightness", "0.5", CVAR_ARCHIVE, "Eternal War's own brightness, of the view alone: 0 for none, 0.5 (as its brightness of 0.5) more than doubles it.", "Eternal War");
	ew_bobbing = Cvar_Get2("r_bobbing", "1", CVAR_ARCHIVE, "Items that turn bob, too.", "Eternal War");
	ew_glows = Cvar_Get2("gl_glows", "1", CVAR_ARCHIVE, "Halos around projectiles and bolts.", "Eternal War");
}
//before its configs: what they set and FTE hasn't
void CLEW_Startup(void)
{
	cvar_t *skill;
	if (!CLEW_IsEternalWar())
		return;
	if (!Cmd_Exists("startmenu"))
		Cmd_AddCommandD("startmenu", CLEW_StartMenu_f, "Eternal War's: shows the menu, unless there's a game.");
	CLEW_Vars();
	Cvar_Get2("blood_level", "0", CVAR_ARCHIVE, "How much blood and gibs there are: 0 to 3.", "Eternal War");
	Cvar_Get2("menu_music", "1", CVAR_ARCHIVE, "Music in the menu.", "Eternal War");
	Cvar_Get2("numbots", "0", 0, "How many bots join a new multiplayer game: 0 to 8.", "Eternal War");
	Cbuf_AddText("set r_fog_linear 1\n", RESTRICT_LOCAL);
	skill = Cvar_FindVar("skill");
	if (skill)
		skill->flags |= CVAR_ARCHIVE;	//it was in its options
}
//after its default.cfg: its best textures and easy (as its own had), and keys for what Quake hasn't: its weapons' second attack and
//prayer (the on-screen buttons send these). Its brightness of 0.5 isn't FTE's, which is that much white: ew_brightness.
void CLEW_DefaultsDone(void)
{
	if (CLEW_IsEternalWar())
		Cbuf_AddText("tex_qual 3\nskill 0\nv_brightness 0\nbind r \"impulse 30\"\nbind e \"impulse 60\"\n", RESTRICT_LOCAL);
}
//the light the player carries goes up and down steps as smoothly as the view does
void CLEW_PlayersLight(vec3_t org)
{
	static float z;
	static double last;
	double dt = cl.time - last;
	last = cl.time;
	if (dt < 0 || dt > 0.25 || fabs(org[2] - z) > 40)
		z = org[2];
	else
		z += (org[2] - z) * (1 - exp(-15*dt));
	org[2] = z;
}
//its menus' choices
qboolean CLEW_Active(void)
{
	return CLEW_IsEternalWar();
}
#endif
