/*
	snd_minimp3.c - MP3 decoding for FTE, via lieff/minimp3.

	WHY THIS FILE EXISTS

	FTE has two other mp3 paths and neither one works on a 64-bit Windows build:

	  * snd_mp3.c wraps libmad, which is GPL and patent-encumbered and so is not
	    distributed with the engine at all -- it will not even compile without a
	    libmad/ tree that nobody has.  AVAIL_MP3 is therefore off.
	  * The ACM path (snd_win.c) asks Windows for the "MPEG Layer-3" codec.
	    There has never been a 64-bit ACM MP3 driver on Windows, and on Windows
	    11 there is not a 32-bit one either.  It fails with
	        Couldn't init decoder
	        Format not recognised: <file>.mp3
	    which is exactly what quakers' qconsole.log was full of.

	The practical effect for the quakers mod was that EVERY .mp3 in the game was
	silent: 153 ambient_generic sources across the Sven Co-op map corpus, the
	target_cdaudio music path (same plugin list), and the mod's own HUD stings.
	A .mp3 LOADS fine -- only the decode fails -- so S_LoadSoundWorker's
	.wav/.opus/.ogg extension fallback never even ran, and dropping a converted
	copy beside the original did nothing.

	minimp3 is a single public-domain (CC0) header with no dependencies, so it
	can just live in the tree.  Registering it here means every existing caller
	-- ambient_generic, the music/cd path, S_LocalSound -- starts working with
	no changes anywhere else.

	A short mp3 is decoded up-front into one PCM block and given to
	ResampleSfx.  One that decodes to PCMSTREAM_MIN_BYTES or more (a music
	track: 3 minutes of stereo are ~30 MB of S16 at 44.1kHz, which stayed in
	memory) is streamed (S_LoadMP3Stream): the file stays in memory compressed,
	and the mixer decodes the frames it reaches.
*/

#include "quakedef.h"

#ifndef SERVERONLY

#include "sound.h"

/* Only MPEG1/2/2.5 Layer 3 -- drop the Layer 1/2 tables we will never use.
   Keeps roughly 15KB out of the binary. */
#define MINIMP3_ONLY_MP3
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

static qboolean QDECL S_LoadMP3Sound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode);

/* How far into the file we will hunt for the first frame sync before deciding
   this is not an mp3 at all.  ID3v2 tags are self-describing and skipped
   exactly, so this only has to cover junk-prefixed or slightly-corrupt files. */
#define MP3_SYNC_SEARCH_LIMIT 65536

/*
	Is this an mp3?

	The plugin list is a chain of sniffers -- returning false hands the buffer to
	the next loader -- so this has to be picky.  A bare "first two bytes look like
	0xFFEx" test aliases against far too much (it matches plenty of raw PCM and
	the odd compressed stream), and a wrong yes here would swallow files the wav
	or vorbis loader should have got.

	Accepted:
	  "ID3"  - an ID3v2 tag, which nothing else in the sound path uses.
	  "\xFF\xFB"-style sync where the version/layer/bitrate/samplerate nibbles are
	           all individually legal AND a second frame header lands exactly
	           frame_bytes later.  Two consecutive valid headers is the standard
	           way to tell a real stream from a coincidence.
*/
static qboolean MP3_ValidFrameHeaderAt (const qbyte *h, const qbyte *end)
{
	int ver, layer, bitrate_idx, samplerate_idx;

	if (end - h < 4)
		return false;
	if (h[0] != 0xff || (h[1] & 0xe0) != 0xe0)
		return false;

	ver            = (h[1] >> 3) & 3;
	layer          = (h[1] >> 1) & 3;
	bitrate_idx    = (h[2] >> 4) & 15;
	samplerate_idx = (h[2] >> 2) & 3;

	if (ver == 1)                   return false;   /* reserved MPEG version */
	if (layer != 1)                 return false;   /* 1 == Layer III */
	if (bitrate_idx == 0 ||
	    bitrate_idx == 15)          return false;   /* "free"/"bad" */
	if (samplerate_idx == 3)        return false;   /* reserved */
	return true;
}

static int MP3_FrameLength (const qbyte *h)
{	/* bits/sec table for Layer III, indexed [mpeg1?][bitrate_idx] */
	static const int br_v1[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
	static const int br_v2[16] = {0, 8,16,24,32,40,48,56, 64, 80, 96,112,128,144,160,0};
	static const int sr_tab[4] = {44100,48000,32000,0};

	int ver            = (h[1] >> 3) & 3;   /* 3=MPEG1, 2=MPEG2, 0=MPEG2.5 */
	int bitrate_idx    = (h[2] >> 4) & 15;
	int samplerate_idx = (h[2] >> 2) & 3;
	int padding        = (h[2] >> 1) & 1;
	int bitrate, samplerate, spf;

	if (sr_tab[samplerate_idx] == 0)
		return 0;
	samplerate = sr_tab[samplerate_idx];
	if (ver == 2)      samplerate /= 2;     /* MPEG2   */
	else if (ver == 0) samplerate /= 4;     /* MPEG2.5 */

	bitrate = ((ver == 3) ? br_v1[bitrate_idx] : br_v2[bitrate_idx]) * 1000;
	if (!bitrate)
		return 0;

	spf = (ver == 3) ? 1152 : 576;          /* samples per Layer III frame */
	return (spf / 8) * bitrate / samplerate + padding;
}

static qboolean MP3_Sniff (const qbyte *data, size_t datalen, size_t *startofs)
{
	size_t ofs = 0;

	if (datalen < 4)
		return false;

	/* Reject known containers by magic BEFORE the sync scan.
	   S_LoadSoundWorker walks the plugin table backwards (snd_mem.c:113) and
	   S_RegisterSoundInputPlugin appends, so this loader is tried ahead of the
	   wav one -- a false positive here does not merely waste time, it steals
	   the file.  And the sync scan does produce them: over 1200 Sven Co-op wavs
	   two of them (shocktrooper/puh.wav, shocktrooper/kur.wav) contain raw PCM
	   that passes the two-consecutive-valid-headers test by chance.  Both start
	   "RIFF", so checking the container magic removes the whole class. */
	if (!strncmp((const char*)data, "RIFF", 4))	return false;	/* wav  */
	if (!strncmp((const char*)data, "OggS", 4))	return false;	/* ogg/opus */
	if (!strncmp((const char*)data, "fLaC", 4))	return false;	/* flac */
	if (!strncmp((const char*)data, "FORM", 4))	return false;	/* aiff */
	if (!strncmp((const char*)data, "RIFX", 4))	return false;	/* big-endian wav */
	if (!strncmp((const char*)data, ".snd", 4))	return false;	/* au   */

	if (datalen > 10 && data[0] == 'I' && data[1] == 'D' && data[2] == '3')
	{	/* ID3v2: 6-byte header then a syncsafe (7 bits per byte) size. */
		size_t tagsize = ((size_t)(data[6] & 0x7f) << 21) |
		                 ((size_t)(data[7] & 0x7f) << 14) |
		                 ((size_t)(data[8] & 0x7f) <<  7) |
		                 ((size_t)(data[9] & 0x7f)      );
		*startofs = 10 + tagsize;
		return (*startofs < datalen);   /* the tag alone is not a sound */
	}

	while (ofs + 4 <= datalen && ofs < MP3_SYNC_SEARCH_LIMIT)
	{
		if (MP3_ValidFrameHeaderAt(data + ofs, data + datalen))
		{
			int len = MP3_FrameLength(data + ofs);
			if (len >= 4)
			{
				if (ofs + len + 4 > datalen)
				{	/* single-frame file: accept, nothing to cross-check against */
					*startofs = ofs;
					return true;
				}
				if (MP3_ValidFrameHeaderAt(data + ofs + len, data + datalen))
				{
					*startofs = ofs;
					return true;
				}
			}
		}
		ofs++;
	}
	return false;
}

/*
	Streaming (see snd_mem.c's streamed sounds).

	A first pass makes the very decode calls the whole decode below makes, in
	order, and records where each starts in the file and where its samples
	start: that pass is the index, and it ends where the whole decode would
	(a format change, the end of the data).  Played straight through, the
	stream makes the same calls on the same decoder, so it gives the same
	samples.  A jump (a seek, or the sound muted and heard again) starts a
	fresh decoder MP3STREAM_PREROLL calls before the target, so the bit
	reservoir, the overlap and the synthesis filter have their history
	again; the index keeps the positions.
*/
#define MP3STREAM_PREROLL	8

typedef struct
{
	size_t ofs;				//in data
	usamplepos_t start;		//its first sample
} mp3streamcall_t;

typedef struct
{
	qbyte *data;
	size_t datalen;
	mp3streamcall_t *call;
	size_t numcalls;
	size_t next;			//the call to make next
	mp3dec_t dec;
	short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
} mp3source_t;

static qboolean MP3Source_Fill(pcmstream_t *ps, usamplepos_t first, usamplepos_t last)
{
	mp3source_t *m = ps->ctx;
	mp3dec_frame_info_t info;
	usamplepos_t end = ps->srcstart + ps->srccount, want;
	size_t lo, hi, mid, k, c;
	int samples;

	if (first >= ps->srcstart && last < end)
		return true;
	if (first < ps->srcstart || first > end)
	{	//not straight on: the call whose samples hold first, with a fresh decoder warmed up before it
		lo = 0;
		hi = m->numcalls;
		while (hi - lo > 1)
		{
			mid = (lo + hi) / 2;
			if (m->call[mid].start <= first)
				lo = mid;
			else
				hi = mid;
		}
		k = lo;
		mp3dec_init(&m->dec);
		for (c = (k > MP3STREAM_PREROLL)?k-MP3STREAM_PREROLL:0; c < k; c++)
			mp3dec_decode_frame(&m->dec, m->data + m->call[c].ofs, (int)(m->datalen - m->call[c].ofs), m->pcm, &info);
		m->next = k;
		ps->srcstart = m->call[k].start;
		ps->srccount = 0;
	}
	else if (first > ps->srcstart)
	{	//what is behind first is done with
		memmove(ps->src, ps->src + (first - ps->srcstart) * ps->channels, (end - first) * ps->channels * sizeof(short));
		ps->srccount = end - first;
		ps->srcstart = first;
	}

	while (ps->srcstart + ps->srccount <= last && m->next < m->numcalls)
	{
		c = m->next++;
		samples = mp3dec_decode_frame(&m->dec, m->data + m->call[c].ofs, (int)(m->datalen - m->call[c].ofs), m->pcm, &info);
		want = ((c + 1 < m->numcalls)?m->call[c+1].start:ps->srcframes) - m->call[c].start;
		if (!S_PCMStream_Grow(ps, ps->srccount + want))
			return false;
		//the index has the count: a frame that comes out short (the reservoir not yet refilled) is padded
		samples = min((usamplepos_t)max(samples, 0), want);
		memcpy(ps->src + ps->srccount * ps->channels, m->pcm, samples * ps->channels * sizeof(short));
		memset(ps->src + (ps->srccount + samples) * ps->channels, 0, (want - samples) * ps->channels * sizeof(short));
		ps->srccount += want;
	}
	return last < ps->srcstart + ps->srccount;
}

static void MP3Source_Close(pcmstream_t *ps)
{
	mp3source_t *m = ps->ctx;
	BZ_Free(m->call);
	BZ_Free(m->data);
	BZ_Free(m);
}

//true if it set the sound up as a stream; false to decode it whole as before
static qboolean S_LoadMP3Stream(sfx_t *s, const qbyte *data, size_t datalen, size_t startofs)
{
	mp3dec_frame_info_t info;
	mp3source_t *m;
	pcmstream_t *ps;
	size_t ofs, maxcalls = 0;
	usamplepos_t total = 0;
	int samples, channels = 0, hz = 0;
	mp3streamcall_t *grown;

	m = BZ_Malloc(sizeof(*m));
	ps = BZ_Malloc(sizeof(*ps));
	if (!m || !ps)
		goto fail;
	memset(m, 0, sizeof(*m));

	//headers only first (nothing decoded), to leave short sounds to the whole decode
	mp3dec_init(&m->dec);
	for (ofs = startofs; ofs < datalen; ofs += info.frame_bytes)
	{
		samples = mp3dec_decode_frame(&m->dec, data + ofs, (int)(datalen - ofs), NULL, &info);
		if (!info.frame_bytes)
			break;
		if (samples && !channels)
			channels = info.channels;
		total += samples;
	}
	if (!channels || total * channels * sizeof(short) < PCMSTREAM_MIN_BYTES)
		goto fail;

	//the index: the whole decode's calls (S_LoadMP3Sound below), decoded the same way
	total = 0;
	channels = 0;
	mp3dec_init(&m->dec);
	for (ofs = startofs; ofs < datalen; ofs += info.frame_bytes)
	{
		samples = mp3dec_decode_frame(&m->dec, data + ofs, (int)(datalen - ofs), m->pcm, &info);
		if (!info.frame_bytes)
			break;
		if (samples)
		{
			if (!channels)
			{
				channels = info.channels;
				hz = info.hz;
				if (channels < 1 || channels > 2 || hz < 1)
					goto fail;
			}
			else if (info.channels != channels || info.hz != hz)
				break;
		}
		if (m->numcalls == maxcalls)
		{
			maxcalls = maxcalls?maxcalls*2:4096;
			grown = BZ_Realloc(m->call, maxcalls * sizeof(*m->call));
			if (!grown)
				goto fail;
			m->call = grown;
		}
		m->call[m->numcalls].ofs = ofs;
		m->call[m->numcalls].start = total;
		m->numcalls++;
		total += samples;
	}
	if (!total || !S_PCMStream_Setup(ps, hz, channels, total))
		goto fail;

	m->data = BZ_Malloc(datalen);	//(the loader frees its copy)
	if (!m->data)
		goto fail;
	memcpy(m->data, data, datalen);
	m->datalen = datalen;
	mp3dec_init(&m->dec);
	m->next = 0;	//played from the start, it makes the whole decode's calls from the first (src is empty at 0)
	ps->ctx = m;
	ps->fill = MP3Source_Fill;
	ps->close = MP3Source_Close;
	S_PCMStream_Attach(s, ps);
	Con_DPrintf("Streaming %s: %i Hz, %i channels, %.1f s\n", s->name, hz, channels, ps->outframes / (double)ps->outrate);
	return true;

fail:
	if (m)
		BZ_Free(m->call);
	BZ_Free(m);
	BZ_Free(ps);
	return false;
}

static qboolean QDECL S_LoadMP3Sound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	mp3dec_t         *dec;
	mp3dec_frame_info_t info;
	size_t            ofs = 0;
	short            *pcm = NULL;
	size_t            pcmsamples = 0;    /* frames written, per channel */
	size_t            pcmcapacity = 0;   /* frames the buffer can hold, per channel */
	int               channels = 0;
	int               hz = 0;
	short             framebuf[MINIMP3_MAX_SAMPLES_PER_FRAME];
	qboolean          ok;

	if (!MP3_Sniff(data, datalen, &ofs))
		return false;
	if (!forcedecode && S_LoadMP3Stream(s, data, datalen, ofs))
		return true;

	/* ~7KB of tables and history; too big for the stack on some of the worker
	   threads this runs on. */
	dec = Z_Malloc(sizeof(*dec));
	mp3dec_init(dec);

	while (ofs < datalen)
	{
		int samples = mp3dec_decode_frame(dec, data + ofs, (int)(datalen - ofs),
		                                  framebuf, &info);

		if (!info.frame_bytes)
			break;              /* out of data, or nothing decodable left */
		ofs += info.frame_bytes;

		if (!samples)
			continue;           /* header-only frame (Xing/Info tag, or resync) */

		if (!channels)
		{	/* first real frame decides the format for the whole file */
			channels = info.channels;
			hz       = info.hz;
			if (channels < 1 || channels > 2 || hz < 1)
			{
				Con_Printf(CON_WARNING"%s: unsupported mp3 format (%i channels, %ihz)\n",
				           s->name, info.channels, info.hz);
				break;
			}
		}
		else if (info.channels != channels || info.hz != hz)
		{	/* Mid-stream format changes are legal MP3 and a nightmare to mix.
			   Stop cleanly and keep what we have rather than interleaving
			   mismatched data into the same buffer. */
			Con_DPrintf("%s: mp3 format changes mid-stream, truncating\n", s->name);
			break;
		}

		if (pcmsamples + samples > pcmcapacity)
		{	/* Grow geometrically; seeded from a bitrate-free estimate so the
			   common case is one or two reallocs, not dozens. */
			size_t want = pcmcapacity ? pcmcapacity * 2 : (pcmsamples + samples) * 64;
			if (want < pcmsamples + samples)
				want = pcmsamples + samples;
			pcm = BZ_Realloc(pcm, want * channels * sizeof(short));
			if (!pcm)
			{
				Z_Free(dec);
				return false;
			}
			pcmcapacity = want;
		}

		memcpy(pcm + pcmsamples * channels, framebuf,
		       samples * channels * sizeof(short));
		pcmsamples += samples;
	}

	Z_Free(dec);

	if (!pcm || !pcmsamples)
	{
		if (pcm)
			BZ_Free(pcm);
		/* Deliberately NOT setting SLS_FAILED.  Returning false hands the
		   buffer to the next loader in the chain, and latching the failure
		   would stop that -- so a file we sniffed wrong would be dead instead
		   of merely mis-guessed.  Only a warning, and only at dprint level,
		   since the honest reading of "sniffed as mp3, decoded to nothing" is
		   that the sniff was wrong. */
		Con_DPrintf("%s: sniffed as mp3 but decoded no audio; trying other loaders\n", s->name);
		return false;
	}

	/* ResampleSfx copies into its own sfxcache_t (it is handed a pointer into
	   the caller's file buffer everywhere else), so our block is ours to free. */
	ok = ResampleSfx(s, hz, channels, QAF_S16, pcmsamples, -1, (qbyte*)pcm);
	BZ_Free(pcm);
	return ok;
}

/*
	Called from S_Init.  Late enough that the static AudioInputPlugins entries
	are in place, so mp3 lands in a free slot above them -- which is what we
	want, since "highest priority is last" and every other loader sniffs a
	format mp3 cannot be confused with anyway.
*/
void S_RegisterMP3Plugin(void)
{
	S_RegisterSoundInputPlugin(NULL, S_LoadMP3Sound);
}

#endif /* !SERVERONLY */
