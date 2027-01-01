#include "quakedef.h"

#ifdef AVAIL_OGGVORBIS
#define OV_EXCLUDE_STATIC_CALLBACKS

#ifdef __MORPHOS__
	#include <exec/exec.h>
	#include <libraries/vorbisfile.h>

	#include <proto/exec.h>
	#include <proto/vorbisfile.h>
#else
	#include <vorbis/vorbisfile.h>
#endif


#ifdef LIBVORBISFILE_STATIC
	#define p_ov_open_callbacks ov_open_callbacks
	#define p_ov_clear ov_clear
	#define p_ov_info ov_info
	#define p_ov_comment ov_comment
	#define p_ov_pcm_total ov_pcm_total
	#define p_ov_time_total ov_time_total
	#define p_ov_read ov_read
	#define p_ov_pcm_seek ov_pcm_seek
#else
	#if defined(__MORPHOS__)

		#define oggvorbislibrary VorbisFileBase
		struct Library *VorbisFileBase;

	#else
		dllhandle_t *oggvorbislibrary;
	#endif

	#ifdef __MORPHOS__
		#define p_ov_open_callbacks(a, b, c, d, e) ov_open_callbacks(a, b, c, d, &e)
		#define p_ov_clear ov_clear
		#define p_ov_info ov_info
		#define p_ov_comment ov_comment
		#define p_ov_pcm_total ov_pcm_total
		#define p_ov_time_total ov_time_total
		#define p_ov_read ov_read
		#define p_ov_pcm_seek ov_pcm_seek
	#else
		int (VARGS *p_ov_open_callbacks) (void *datasource, OggVorbis_File *vf, char *initial, long ibytes, ov_callbacks callbacks);
		int (VARGS *p_ov_clear)(OggVorbis_File *vf);
		vorbis_info *(VARGS *p_ov_info)(OggVorbis_File *vf,int link);
		vorbis_comment *(VARGS *p_ov_comment) (OggVorbis_File *vf,int link);
		ogg_int64_t (VARGS *p_ov_pcm_total)(OggVorbis_File *vf,int i);
		double (VARGS *p_ov_time_total)(OggVorbis_File *vf,int i);
		long (VARGS *p_ov_read)(OggVorbis_File *vf,char *buffer,int length,int bigendianp,int word,int sgned,int *bitstream);
		int (VARGS *p_ov_pcm_seek)(OggVorbis_File *vf,ogg_int64_t pos);
	#endif
#endif


/*
Ogg Vorbis. A long one (PCMSTREAM_MIN_BYTES or more decoded: music) is a pcm stream (snd_mem.c): vorbisfile decodes
the frames the mixer reaches, sample-exact seeks included, and the stream resamples them as ResampleSfx would. A
short one is decoded whole at load and given to ResampleSfx, as wavs and mp3s are.
Both used to be decoded in pieces of one ov_read each (some 1000 frames), each piece resampled on its own by
SND_ResampleStream with s_linearresample_stream (0, nearest): the position restarted at every piece, which dropped
a fraction of a frame each time and put a step in the waveform 40 times a second, over the nearest-sample aliasing.
*/
typedef struct {
	unsigned char *start;	//the file, which vorbisfile reads through the callbacks
	unsigned long length;
	unsigned long pos;
	int srcspeed;
	int srcchannels;
	OggVorbis_File vf;

	sfx_t *s;
} ovdecoderbuffer_t;

static size_t VARGS read_func (void *ptr, size_t size, size_t nmemb, void *datasource)
{
	ovdecoderbuffer_t *buffer = datasource;
	int spare = buffer->length - buffer->pos;

	if (size*nmemb > spare)
		nmemb = spare / size;
	memcpy(ptr, &buffer->start[buffer->pos], size*nmemb);
	buffer->pos += size*nmemb;
	return nmemb;
}

static int VARGS seek_func (void *datasource, ogg_int64_t offset, int whence)
{
	ovdecoderbuffer_t *buffer = datasource;
	switch(whence)
	{
	case SEEK_SET:
		buffer->pos = offset;
		break;
	case SEEK_END:
		buffer->pos = buffer->length+offset;
		break;
	case SEEK_CUR:
		buffer->pos+=offset;
		break;
	}
	return 0;
}

static int VARGS close_func (void *datasource)
{
	ovdecoderbuffer_t *buffer = datasource;
	BZ_Free(buffer->start);
	buffer->start=0;
	return 0;
}

static long VARGS tell_func (void *datasource)
{
	ovdecoderbuffer_t *buffer = datasource;
	return buffer->pos;
}
static ov_callbacks callbacks = {
	read_func,
	seek_func,
	close_func,
	tell_func,
};
static qboolean OV_StartDecode(unsigned char *start, unsigned long length, ovdecoderbuffer_t *buffer)
{
#ifndef LIBVORBISFILE_STATIC
	static qboolean tried;
#ifndef __MORPHOS__
	static dllfunction_t funcs[] =
	{
		{(void*)&p_ov_open_callbacks, "ov_open_callbacks"},
		{(void*)&p_ov_comment, "ov_comment"},
		{(void*)&p_ov_pcm_total, "ov_pcm_total"},
		{(void*)&p_ov_time_total, "ov_time_total"},
		{(void*)&p_ov_clear, "ov_clear"},
		{(void*)&p_ov_info, "ov_info"},
		{(void*)&p_ov_read, "ov_read"},
		{(void*)&p_ov_pcm_seek, "ov_pcm_seek"},
		{NULL}
	};
#endif

	if (!oggvorbislibrary && !tried)
#if defined(__MORPHOS__)
	{
		VorbisFileBase = OpenLibrary("vorbisfile.library", 2);
		if (!VorbisFileBase)
		{
			Con_Printf("Unable to open vorbisfile.library version 2\n");
		}
	}
#elif defined(_WIN32)
	{
		oggvorbislibrary = Sys_LoadLibrary("vorbisfile", funcs);
		if (!oggvorbislibrary)
			oggvorbislibrary = Sys_LoadLibrary("libvorbisfile", funcs);

		if (!oggvorbislibrary)
		{
			oggvorbislibrary = Sys_LoadLibrary("libvorbisfile-3", funcs);
			if (!oggvorbislibrary)
				oggvorbislibrary = Sys_LoadLibrary("libvorbisfile", funcs);
		}

		if (!oggvorbislibrary)
			Con_Printf("Couldn't load DLL: \"vorbisfile.dll\" or \"libvorbisfile-3\".\n");
	}
#elif defined(__ANDROID__) //karin: libvorbisfile.so
	{
		oggvorbislibrary = Sys_LoadLibrary("libvorbis", funcs);
		if (!oggvorbislibrary)
			Con_Printf("Couldn't load library: \"libvorbis\".\n");
	}
#else
	{
		oggvorbislibrary = Sys_LoadLibrary("libvorbisfile.so.3", funcs);
		if (!oggvorbislibrary)
			oggvorbislibrary = Sys_LoadLibrary("libvorbisfile", funcs);
		if (!oggvorbislibrary)
			Con_Printf("Couldn't load library: \"libvorbisfile\".\n");
	}
#endif

	tried = true;

	if (!oggvorbislibrary)
	{
		Con_Printf("ogg vorbis library is not loaded.\n");
		return false;
	}
#endif

	buffer->start = start;
	buffer->length = length;
	buffer->pos = 0;
	if (p_ov_open_callbacks(buffer, &buffer->vf, NULL, 0, callbacks))
	{
		Con_Printf("Input %s does not appear to be an Ogg Vorbis bitstream.\n", buffer->s->name);
		return false;
	}

  /* Print the comments plus a few lines about the bitstream we're
     decoding */
  {
//    char **ptr=p_ov_comment(&buffer->vf,-1)->user_comments;
    vorbis_info *vi=p_ov_info(&buffer->vf,-1);

	if (vi->channels < 1 || vi->channels > 2)
	{
		p_ov_clear (&buffer->vf);
		Con_Printf("Input %s has %i channels.\n", buffer->s->name, vi->channels);
		return false;
	}

	buffer->srcchannels = vi->channels;
	buffer->srcspeed = vi->rate;
/*
    while(*ptr){
      Con_Printf("%s\n",*ptr);
      ptr++;
    }
    Con_Printf("\nBitstream is %d channel, %ldHz\n",vi->channels,vi->rate);
    Con_Printf("\nDecoded length: %ld samples\n",
	    (long)p_ov_pcm_total(&buffer->vf,-1));
    Con_Printf("Encoded by: %s\n\n",p_ov_comment(&buffer->vf,-1)->vendor);
*/  }
	//vorbisfile read the caller's buffer to open it; from now on it reads its own copy (from the same position)
	buffer->start = BZ_Malloc(length);
	memcpy(buffer->start, start, length);
	return true;
}


static void OVSource_Describe(pcmstream_t *ps, char *name, size_t namesize)
{
	ovdecoderbuffer_t *dec = ps->ctx;
	vorbis_comment *c = p_ov_comment(&dec->vf, -1);
	int i;
	const char *artist = NULL;
	const char *title = NULL;
	for (i = 0; c && i < c->comments; i++)
	{
		//(field names are case-insensitive: encoders write "title=" as often as "TITLE=")
		if (!Q_strncasecmp(c->user_comments[i], "ARTIST=", 7))
			artist = c->user_comments[i]+7;
		else if (!Q_strncasecmp(c->user_comments[i], "TITLE=", 6))
			title = c->user_comments[i]+6;
	}

	if (artist && title)
		Q_snprintfz(name, namesize, "%s - %s", artist, title);
	else if (title)
		Q_snprintfz(name, namesize, "%s", title);
}

static qboolean OVSource_Fill(pcmstream_t *ps, usamplepos_t first, usamplepos_t last)
{
	ovdecoderbuffer_t *dec = ps->ctx;
	usamplepos_t end = ps->srcstart + ps->srccount;
	int current_section = 0;
	long bytesread;

	if (first >= ps->srcstart && last < end)
		return true;
	if (first < ps->srcstart || first > end)
	{	//not straight on: vorbisfile's seek is sample exact
		if (p_ov_pcm_seek(&dec->vf, first) != 0)
			return false;
		ps->srcstart = first;
		ps->srccount = 0;
	}
	else if (first > ps->srcstart)
	{	//what is behind first is done with
		memmove(ps->src, ps->src + (first - ps->srcstart) * ps->channels, (end - first) * ps->channels * sizeof(short));
		ps->srccount = end - first;
		ps->srcstart = first;
	}

	while (ps->srcstart + ps->srccount <= last)
	{
		if (!S_PCMStream_Grow(ps, ps->srccount + 4096))
			return false;
		bytesread = p_ov_read(&dec->vf, (char *)(ps->src + ps->srccount * ps->channels), (int)((ps->srcsize - ps->srccount) * ps->channels * sizeof(short)), bigendian, 2, 1, &current_section);
		if (bytesread <= 0)
		{
			if (bytesread != 0)	//0==eof
				Con_DPrintf("ogg decoding failed %li\n", bytesread);
			break;
		}
		ps->srccount += bytesread / (ps->channels * sizeof(short));
	}
	return last < ps->srcstart + ps->srccount;
}

static void OVSource_Close(pcmstream_t *ps)
{
	ovdecoderbuffer_t *dec = ps->ctx;
	p_ov_clear(&dec->vf);	//(close_func frees its copy of the file)
	BZ_Free(dec);
}

qboolean QDECL S_LoadOVSound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	ovdecoderbuffer_t *buffer;
	pcmstream_t *ps;
	ogg_int64_t total;
	short *pcm, *grown;
	size_t frames, capacity;
	int channels, speed;
	int current_section = 0;
	long bytesread;
	qboolean ok;

	if (datalen < 4 || strncmp(data, "OggS", 4))
		return false;

	buffer = BZ_Malloc(sizeof(ovdecoderbuffer_t));
	memset(buffer, 0, sizeof(*buffer));
	buffer->s = s;
	if (!OV_StartDecode(data, datalen, buffer))
	{
		BZ_Free(buffer);
		FTE_Give(s->loadstate, SLS_FAILED);	//failed!
		return false;
	}
	s->loopstart = -1;
	channels = buffer->srcchannels;
	speed = buffer->srcspeed;

	total = p_ov_pcm_total(&buffer->vf, -1);
	if (!forcedecode && total > 0)
	{
		ps = BZ_Malloc(sizeof(*ps));
		if (S_PCMStream_Setup(ps, speed, channels, (usamplepos_t)total))
		{
			ps->ctx = buffer;
			ps->fill = OVSource_Fill;
			ps->close = OVSource_Close;
			ps->describe = OVSource_Describe;
			S_PCMStream_Attach(s, ps);
			return true;
		}
		BZ_Free(ps);
	}

	//short, or wanted whole: decoded now, then resampled as any other sound (pcm_total can be short of it)
	capacity = ((total > 0)?(size_t)total:0) + 4096;
	frames = 0;
	pcm = BZ_Malloc(capacity * channels * sizeof(short));
	for (;;)
	{
		if (frames + 4096 > capacity)
		{
			capacity *= 2;
			grown = BZ_Realloc(pcm, capacity * channels * sizeof(short));
			if (!grown)
				break;
			pcm = grown;
		}
		bytesread = p_ov_read(&buffer->vf, (char *)(pcm + frames * channels), (int)((capacity - frames) * channels * sizeof(short)), bigendian, 2, 1, &current_section);
		if (bytesread <= 0)
		{
			if (bytesread != 0)	//0==eof
				Con_Printf("ogg decoding failed %li\n", bytesread);
			break;
		}
		frames += bytesread / (channels * sizeof(short));
	}
	p_ov_clear(&buffer->vf);	//(close_func frees its copy of the file)
	BZ_Free(buffer);

	ok = frames && ResampleSfx(s, speed, channels, QAF_S16, (int)frames, -1, (qbyte *)pcm);
	BZ_Free(pcm);
	if (!ok)
		FTE_Give(s->loadstate, SLS_FAILED);
	return ok;
}

#endif

