/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// snd_mem.c: sound caching

#include "quakedef.h"

#include "winquake.h"
#include "fs.h"

typedef struct
{
	int		format;
	int		rate;
	int		bitwidth;
	int		numchannels;
	int		loopstart;
	int		samples;
	int		dataofs;		// chunk starts this many bytes from file start
	int		datalen;		// the data chunk's bytes
	int		blockalign;		// nBlockAlign (IMA ADPCM: a block's bytes)
	int		samplesperblock;	// IMA ADPCM: the samples (per channel) a block decodes to
} wavinfo_t;

static wavinfo_t GetWavinfo (char *name, qbyte *wav, int wavlength);

#define LINEARUPSCALE(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
		outnlsamps = floor(1.0 / scale); \
		outsamps -= outnlsamps; \
	\
		while (outsamps) \
		{ \
			*out = ((0xFFFF - inaccum)*in[0] + inaccum*in[1]) >> (16 - outlshift + outrshift); \
			inaccum += infrac; \
			in += (inaccum >> 16); \
			inaccum &= 0xFFFF; \
			out++; \
			outsamps--; \
		} \
		while (outnlsamps) \
		{ \
			*out = (*in >> outrshift) << outlshift; \
			out++; \
			outnlsamps--; \
		} \
	}

#define LINEARUPSCALESTEREO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
		outnlsamps = floor(1.0 / scale); \
		outsamps -= outnlsamps; \
	\
		while (outsamps) \
		{ \
			out[0] = ((0xFFFF - inaccum)*in[0] + inaccum*in[2]) >> (16 - outlshift + outrshift); \
			out[1] = ((0xFFFF - inaccum)*in[1] + inaccum*in[3]) >> (16 - outlshift + outrshift); \
			inaccum += infrac; \
			in += (inaccum >> 16) * 2; \
			inaccum &= 0xFFFF; \
			out += 2; \
			outsamps--; \
		} \
		while (outnlsamps) \
		{ \
			out[0] = (in[0] >> outrshift) << outlshift; \
			out[1] = (in[1] >> outrshift) << outlshift; \
			out += 2; \
			outnlsamps--; \
		} \
	}

#define LINEARUPSCALESTEREOTOMONO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
		outnlsamps = floor(1.0 / scale); \
		outsamps -= outnlsamps; \
	\
		while (outsamps) \
		{ \
			*out = ((((0xFFFF - inaccum)*in[0] + inaccum*in[2]) >> (16 - outlshift + outrshift)) + \
				(((0xFFFF - inaccum)*in[1] + inaccum*in[3]) >> (16 - outlshift + outrshift))) >> 1; \
			inaccum += infrac; \
			in += (inaccum >> 16) * 2; \
			inaccum &= 0xFFFF; \
			out++; \
			outsamps--; \
		} \
		while (outnlsamps) \
		{ \
			out[0] = (((in[0] >> outrshift) << outlshift) + ((in[1] >> outrshift) << outlshift)) >> 1; \
			out++; \
			outnlsamps--; \
		} \
	}

#define LINEARDOWNSCALE(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = outrate / (double)inrate; \
		infrac = floor(scale * 65536); \
		inaccum = 0; \
		insamps--; \
		outsampleft = 0; \
	\
		while (insamps) \
		{ \
			inaccum += infrac; \
			if (inaccum >> 16) \
			{ \
				inaccum &= 0xFFFF; \
				outsampleft += (infrac - inaccum) * (*in); \
				*out = outsampleft >> (16 - outlshift + outrshift); \
				out++; \
				outsampleft = inaccum * (*in); \
			} \
			else \
				outsampleft += infrac * (*in); \
			in++; \
			insamps--; \
		} \
		outsampleft += (0xFFFF - inaccum) * (*in);\
		*out = outsampleft >> (16 - outlshift + outrshift); \
	}

#define LINEARDOWNSCALESTEREO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = outrate / (double)inrate; \
		infrac = floor(scale * 65536); \
		inaccum = 0; \
		insamps--; \
		outsampleft = 0; \
		outsampright = 0; \
	\
		while (insamps) \
		{ \
			inaccum += infrac; \
			if (inaccum >> 16) \
			{ \
				inaccum &= 0xFFFF; \
				outsampleft += (infrac - inaccum) * in[0]; \
				outsampright += (infrac - inaccum) * in[1]; \
				out[0] = outsampleft >> (16 - outlshift + outrshift); \
				out[1] = outsampright >> (16 - outlshift + outrshift); \
				out += 2; \
				outsampleft = inaccum * in[0]; \
				outsampright = inaccum * in[1]; \
			} \
			else \
			{ \
				outsampleft += infrac * in[0]; \
				outsampright += infrac * in[1]; \
			} \
			in += 2; \
			insamps--; \
		} \
		outsampleft += (0xFFFF - inaccum) * in[0];\
		outsampright += (0xFFFF - inaccum) * in[1];\
		out[0] = outsampleft >> (16 - outlshift + outrshift); \
		out[1] = outsampright >> (16 - outlshift + outrshift); \
	}

#define LINEARDOWNSCALESTEREOTOMONO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = outrate / (double)inrate; \
		infrac = floor(scale * 65536); \
		inaccum = 0; \
		insamps--; \
		outsampleft = 0; \
	\
		while (insamps) \
		{ \
			inaccum += infrac; \
			if (inaccum >> 16) \
			{ \
				inaccum &= 0xFFFF; \
				outsampleft += (infrac - inaccum) * ((in[0] + in[1]) >> 1); \
				*out = outsampleft >> (16 - outlshift + outrshift); \
				out++; \
				outsampleft = inaccum * ((in[0] + in[1]) >> 1); \
			} \
			else \
				outsampleft += infrac * ((in[0] + in[1]) >> 1); \
			in += 2; \
			insamps--; \
		} \
		outsampleft += (0xFFFF - inaccum) * ((in[0] + in[1]) >> 1);\
		*out = outsampleft >> (16 - outlshift + outrshift); \
	}

#define STANDARDRESCALE(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
	\
		while (outsamps) \
		{ \
			*out = (*in >> outrshift) << outlshift; \
			inaccum += infrac; \
			in += (inaccum >> 16); \
			inaccum &= 0xFFFF; \
			out++; \
			outsamps--; \
		} \
	}

#define STANDARDRESCALESTEREO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
	\
		while (outsamps) \
		{ \
			out[0] = (in[0] >> outrshift) << outlshift; \
			out[1] = (in[1] >> outrshift) << outlshift; \
			inaccum += infrac; \
			in += (inaccum >> 16) * 2; \
			inaccum &= 0xFFFF; \
			out += 2; \
			outsamps--; \
		} \
	}

#define STANDARDRESCALESTEREOTOMONO(in, inrate, insamps, out, outrate, outlshift, outrshift) \
	{ \
		scale = inrate / (double)outrate; \
		infrac = floor(scale * 65536); \
		outsamps = insamps / scale; \
		inaccum = 0; \
	\
		while (outsamps) \
		{ \
			out[0] = (((in[0] >> outrshift) << outlshift) + ((in[1] >> outrshift) << outlshift)) >> 1; \
			inaccum += infrac; \
			in += (inaccum >> 16) * 2; \
			inaccum &= 0xFFFF; \
			out++; \
			outsamps--; \
		} \
	}

#define QUICKCONVERT(in, insamps, out, outlshift, outrshift) \
	{ \
		while (insamps) \
		{ \
			*out = (*in >> outrshift) << outlshift; \
			out++; \
			in++; \
			insamps--; \
		} \
	}

#define QUICKCONVERTSTEREOTOMONO(in, insamps, out, outlshift, outrshift) \
	{ \
		while (insamps) \
		{ \
			*out = (((in[0] >> outrshift) << outlshift) + ((in[1] >> outrshift) << outlshift)) >> 1; \
			out++; \
			in += 2; \
			insamps--; \
		} \
	}

// SND_ResampleStream: takes a sound stream and converts with given parameters. Limited to
// 8-16-bit signed conversions and mono-to-mono/stereo-to-stereo conversions.
// Not an in-place algorithm.
void SND_ResampleStream (const void *in, int inrate, qaudiofmt_t informat, int inchannels, int insamps, void *out, int outrate, qaudiofmt_t outformat, int outchannels, int resampstyle)
{
	double scale;
	const signed char *in8 = (const signed char *)in;
	const short *in16 = (const short *)in;
	signed char *out8 = (signed char *)out;
	short *out16 = (short *)out;
	int outsamps, outnlsamps, outsampleft, outsampright;
	int infrac, inaccum;

	if (insamps <= 0)
		return;

	if (inchannels == outchannels && informat == outformat && inrate == outrate)
	{
		memcpy(out, in, informat*insamps*inchannels);
		return;
	}

	if (inchannels == 1 && outchannels == 1)
	{
		if (informat == QAF_S8)
		{
			if (outformat == QAF_S8)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALE(in8, inrate, insamps, out8, outrate, 0, 0)
					else
						STANDARDRESCALE(in8, inrate, insamps, out8, outrate, 0, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALE(in8, inrate, insamps, out8, outrate, 0, 0)
					else
						STANDARDRESCALE(in8, inrate, insamps, out8, outrate, 0, 0)
				}
				return;
			}
			else if (outformat == QAF_S16)
			{
				if (inrate == outrate) // quick convert
					QUICKCONVERT(in8, insamps, out16, 8, 0)
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALE(in8, inrate, insamps, out16, outrate, 8, 0)
					else
						STANDARDRESCALE(in8, inrate, insamps, out16, outrate, 8, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALE(in8, inrate, insamps, out16, outrate, 8, 0)
					else
						STANDARDRESCALE(in8, inrate, insamps, out16, outrate, 8, 0)
				}
				return;
			}
		}
		else if (informat == QAF_S16) // 16-bit
		{
			if (outformat == QAF_S16)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALE(in16, inrate, insamps, out16, outrate, 0, 0)
					else
						STANDARDRESCALE(in16, inrate, insamps, out16, outrate, 0, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALE(in16, inrate, insamps, out16, outrate, 0, 0)
					else
						STANDARDRESCALE(in16, inrate, insamps, out16, outrate, 0, 0)
				}
				return;
			}
			else if (outformat == QAF_S8)
			{
				if (inrate == outrate) // quick convert
					QUICKCONVERT(in16, insamps, out8, 0, 8)
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALE(in16, inrate, insamps, out8, outrate, 0, 8)
					else
						STANDARDRESCALE(in16, inrate, insamps, out8, outrate, 0, 8)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALE(in16, inrate, insamps, out8, outrate, 0, 8)
					else
						STANDARDRESCALE(in16, inrate, insamps, out8, outrate, 0, 8)
				}
				return;
			}
		}
	}
	else if (outchannels == 2 && inchannels == 2)
	{
		if (informat == QAF_S8)
		{
			if (outformat == QAF_S8)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREO(in8, inrate, insamps, out8, outrate, 0, 0)
					else
						STANDARDRESCALESTEREO(in8, inrate, insamps, out8, outrate, 0, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALESTEREO(in8, inrate, insamps, out8, outrate, 0, 0)
					else
						STANDARDRESCALESTEREO(in8, inrate, insamps, out8, outrate, 0, 0)
				}
				return;
			}
			else
			{
				if (inrate == outrate) // quick convert
				{
					insamps *= 2;
					QUICKCONVERT(in8, insamps, out16, 8, 0)
				}
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREO(in8, inrate, insamps, out16, outrate, 8, 0)
					else
						STANDARDRESCALESTEREO(in8, inrate, insamps, out16, outrate, 8, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALESTEREO(in8, inrate, insamps, out16, outrate, 8, 0)
					else
						STANDARDRESCALESTEREO(in8, inrate, insamps, out16, outrate, 8, 0)
				}
			}
		}
		else if (informat == QAF_S16) // 16-bit
		{
			if (outformat == QAF_S16)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREO(in16, inrate, insamps, out16, outrate, 0, 0)
					else
						STANDARDRESCALESTEREO(in16, inrate, insamps, out16, outrate, 0, 0)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALESTEREO(in16, inrate, insamps, out16, outrate, 0, 0)
					else
						STANDARDRESCALESTEREO(in16, inrate, insamps, out16, outrate, 0, 0)
				}
			}
			else if (outformat == QAF_S8)
			{
				if (inrate == outrate) // quick convert
				{
					insamps *= 2;
					QUICKCONVERT(in16, insamps, out8, 0, 8)
				}
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREO(in16, inrate, insamps, out8, outrate, 0, 8)
					else
						STANDARDRESCALESTEREO(in16, inrate, insamps, out8, outrate, 0, 8)
				}
				else // downsample
				{
					if (resampstyle > 1)
						LINEARDOWNSCALESTEREO(in16, inrate, insamps, out8, outrate, 0, 8)
					else
						STANDARDRESCALESTEREO(in16, inrate, insamps, out8, outrate, 0, 8)
				}
			}
		}
	}
#if 0
	else if (outchannels == 1 && inchannels == 2)
	{
		if (informat == QAF_S8)
		{
			if (outformat == QAF_S8)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREOTOMONO(in8, inrate, insamps, out8, outrate, 0, 0)
					else
						STANDARDRESCALESTEREOTOMONO(in8, inrate, insamps, out8, outrate, 0, 0)
				}
				else // downsample
					STANDARDRESCALESTEREOTOMONO(in8, inrate, insamps, out8, outrate, 0, 0)
			}
			else if (outformat == QAF_S16)
			{
				if (inrate == outrate) // quick convert
					QUICKCONVERTSTEREOTOMONO(in8, insamps, out16, 8, 0)
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREOTOMONO(in8, inrate, insamps, out16, outrate, 8, 0)
					else
						STANDARDRESCALESTEREOTOMONO(in8, inrate, insamps, out16, outrate, 8, 0)
				}
				else // downsample
					STANDARDRESCALESTEREOTOMONO(in8, inrate, insamps, out16, outrate, 8, 0)
			}
		}
		else if (informat == QAF_S16) // 16-bit
		{
			if (outformat == QAF_S16)
			{
				if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREOTOMONO(in16, inrate, insamps, out16, outrate, 0, 0)
					else
						STANDARDRESCALESTEREOTOMONO(in16, inrate, insamps, out16, outrate, 0, 0)
				}
				else // downsample
					STANDARDRESCALESTEREOTOMONO(in16, inrate, insamps, out16, outrate, 0, 0)
			}
			else if (outformat == QAF_S8)
			{
				if (inrate == outrate) // quick convert
					QUICKCONVERTSTEREOTOMONO(in16, insamps, out8, 0, 8)
				else if (inrate < outrate) // upsample
				{
					if (resampstyle)
						LINEARUPSCALESTEREOTOMONO(in16, inrate, insamps, out8, outrate, 0, 8)
					else
						STANDARDRESCALESTEREOTOMONO(in16, inrate, insamps, out8, outrate, 0, 8)
				}
				else // downsample
					STANDARDRESCALESTEREOTOMONO(in16, inrate, insamps, out8, outrate, 0, 8)
			}
		}
	}
#endif
}

/*
================
ResampleSfx
================
*/
//no longer static: snd_minimp3.c decodes a whole mp3 up front and needs the same
//"here is a PCM block, resample it into the sfxcache" handoff S_LoadWavSound uses.
qboolean ResampleSfx (sfx_t *sfx, int inrate, int inchannels, qaudiofmt_t informat, int insamps, int inloopstart, qbyte *data)
{
	extern cvar_t snd_linearresample;
	extern cvar_t snd_loadasstereo;
	double scale;
	sfxcache_t	*sc;
	int outsamps;
	int len;
	qaudiofmt_t outformat;

	scale = snd_speed / (double)inrate;
	outsamps = insamps * scale;
	if (snd_loadas8bit.ival < 0)
		outformat = QAF_S16;
	else if (snd_loadas8bit.ival)
		outformat = QAF_S8;
#ifdef HAVE_LEGACY
	else if (informat == QAF_S8 && inrate != snd_speed && CLEW_Active())
		outformat = QAF_S16;	//rounded to 8 bits again what's quiet turns grainy, and most of its sounds have quiet ends
#endif
	else
		outformat = informat;
	len = outsamps * QAF_BYTES(outformat) * inchannels;

	sfx->decoder.buf = sc = BZ_Malloc(sizeof(sfxcache_t) + len);
	if (!sc)
	{
		return false;
	}

	sc->numchannels = inchannels;
	sc->format = outformat;
	sc->speed = snd_speed;
	sc->length = outsamps;
	sc->soundoffset = 0;
	sc->data = (qbyte*)(sc+1);
	if (inloopstart == -1)
		sfx->loopstart = inloopstart;
	else
		sfx->loopstart = inloopstart * scale;

	SND_ResampleStream (data,
		inrate,
		informat,
		inchannels,
		insamps,
		sc->data,
		sc->speed,
		sc->format,
		sc->numchannels,
		snd_linearresample.ival);

	if (inchannels == 1 && snd_loadasstereo.ival)
	{	//I'm implementing this to work around what looks like a firefox bug, where mono buffers don't get played (but stereo works just fine despite all the spacialisation issues associated with that).
		sfxcache_t *nc = sfx->decoder.buf = BZ_Malloc(sizeof(sfxcache_t) + len*2);
		*nc = *sc;
		nc->data = (qbyte*)(nc+1);
		SND_ResampleStream (sc->data,
			sc->speed,
			sc->format,
			sc->numchannels,
			outsamps,
			nc->data,
			nc->speed*2,
			nc->format,
			nc->numchannels,
			false);
		nc->numchannels *= 2;
		BZ_Free(sc);
	}

	return true;
}

//=============================================================================
#ifdef PACKAGE_DOOMWAD
#define DSPK_RATE 140
#define DSPK_BASE 170.0
#define DSPK_EXP 0.0433

/*
qboolean QDECL S_LoadDoomSpeakerSound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	sfxcache_t	*sc;

	// format data from Unofficial Doom Specs v1.6
	unsigned short *dataus;
	int samples, len, inrate, inaccum;
	qbyte *outdata;
	qbyte towrite;
	double timeraccum, timerfreq;

	if (datalen < 4)
		return NULL;

	dataus = (unsigned short*)data;

	if (LittleShort(dataus[0]) != 0)
		return NULL;

	samples = LittleShort(dataus[1]);

	data += 4;
	datalen -= 4;

	if (datalen != samples)
		return NULL;

	len = (int)((double)samples * (double)snd_speed / DSPK_RATE);

	sc = Cache_Alloc (&s->cache, len + sizeof(sfxcache_t), s->name);
	if (!sc)
	{
		return NULL;
	}

	sc->length = len;
	s->loopstart = -1;
	sc->numchannels = 1;
	sc->width = 1;
	sc->speed = snd_speed;

	timeraccum = 0;
	outdata = sc->data;
	towrite = 0x40;
	inrate = (int)((double)snd_speed / DSPK_RATE);
	inaccum = inrate;
	if (*data)
		timerfreq = DSPK_BASE * pow((double)2.0, DSPK_EXP * (*data));
	else
		timerfreq = 0;

	while (len > 0)
	{
		timeraccum += timerfreq;
		if (timeraccum > (float)snd_speed)
		{
			towrite ^= 0xFF; // swap speaker component
			timeraccum -= (float)snd_speed;
		}

		inaccum--;
		if (!inaccum)
		{
			data++;
			if (*data)
				timerfreq = DSPK_BASE * pow((double)2.0, DSPK_EXP * (*data));
			inaccum = inrate;
		}
		*outdata = towrite;
		outdata++;
		len--;
	}

	return sc;
}
*/
static qboolean QDECL S_LoadDoomSound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	// format data from Unofficial Doom Specs v1.6
	unsigned short *dataus;
	int samples, rate;

	if (datalen < 8)
		return false;

	dataus = (unsigned short*)data;

	if (LittleShort(dataus[0]) != 3)
		return false;

	rate = LittleShort(dataus[1]);
	samples = LittleShort(dataus[2]);

	data += 8;
	datalen -= 8;

	if (datalen != samples)
		return false;

	COM_CharBias(data, datalen);

	return ResampleSfx (s, rate, 1, 1, samples, -1, data);
}
#endif

//IMA ADPCM (WAVE_FORMAT_IMA_ADPCM, 0x11: Daikatana's sounds) to 16 bit samples. Each block: per channel a header (the
//first sample, the step index, a pad byte), then 4 bit codes - mono a byte two samples (the low nibble first), stereo
//4 bytes (8 samples) of the left channel, then 4 of the right, in turn. outframes: the samples per channel wanted.
static void S_DecodeIMAADPCM(const qbyte *in, size_t inlen, int blockalign, int channels, int samplesperblock,
	short *out, int outframes)
{
	static const int steps[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
		107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
		876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
		5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
		24623, 27086, 29794, 32767};
	static const int indexadjust[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
	int frame = 0;

	while (frame < outframes && inlen > (size_t)(4*channels))
	{
		size_t blocklen = min(inlen, (size_t)blockalign);
		int pred[2], index[2], c, i, n, blockframes;
		const qbyte *code = in + 4*channels;

		for (c = 0; c < channels; c++)
		{
			pred[c] = (short)(in[c*4+0] | (in[c*4+1]<<8));
			index[c] = bound(0, in[c*4+2], 88);
			out[frame*channels + c] = pred[c];
		}
		blockframes = min(samplesperblock, (int)((blocklen - 4*channels)*2/channels + 1));
		blockframes = min(blockframes, outframes - frame);

		//the codes after the header: per channel runs of 8 samples (4 bytes), channel after channel
		for (i = 1; i < blockframes; i++)
		{
			for (c = 0; c < channels; c++)
			{
				int k = i - 1;	//the code's number for this channel
				size_t byte = (size_t)(k/8)*4*channels + c*4 + (k%8)/2;
				int step, diff;
				if (4*channels + byte >= blocklen)
					break;
				n = (k & 1) ? (code[byte]>>4) : (code[byte]&15);

				step = steps[index[c]];
				diff = step>>3;
				if (n & 1) diff += step>>2;
				if (n & 2) diff += step>>1;
				if (n & 4) diff += step;
				pred[c] += (n & 8) ? -diff : diff;
				pred[c] = bound(-32768, pred[c], 32767);
				index[c] = bound(0, index[c] + indexadjust[n], 88);
				out[(frame+i)*channels + c] = pred[c];
			}
		}
		frame += blockframes;
		in += blocklen;
		inlen -= blocklen;
	}
	//(a short file: silence after it)
	if (frame < outframes)
		memset(out + frame*channels, 0, sizeof(*out)*(outframes-frame)*channels);
}

static qboolean QDECL S_LoadWavSound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	wavinfo_t	info;
	qaudiofmt_t	format;

	if (datalen < 4 || strncmp(data, "RIFF", 4))
		return false;

	info = GetWavinfo (s->name, data, datalen);
	if (info.numchannels < 1 || info.numchannels > 2)
	{
		FTE_Give(s->loadstate, SLS_FAILED);
		Con_Printf ("%s has an unsupported quantity of channels.\n",s->name);
		return false;
	}

	if (info.format == 1 && info.bitwidth == 8)	//unsigned bytes
	{
		COM_CharBias(data + info.dataofs, info.samples*info.numchannels);
		format = QAF_S8;
	}
	else if (info.format == 1 && (info.bitwidth > 8 && info.bitwidth <= 16))	//signed shorts
	{
		COM_SwapLittleShortBlock((short *)(data + info.dataofs), info.samples*info.numchannels);
		format = QAF_S16;
	}
	else if (info.format == 1 && (info.bitwidth > 16 && info.bitwidth <= 24))
	{	//packed
		short *out = (short *)(data + info.dataofs);
		qbyte *in = (qbyte *)(data + info.dataofs);
		int s;
		size_t samples = info.samples*info.numchannels;
		while(samples --> 0)
		{
			s  = *in++<<0;
			s |= *in++<<8;
			s |= *in++<<16;
			s |= 0    <<24;
			*out++ = s>>8;	//just drop the least significant bits.
		}
		format = QAF_S16;
	}
	else if (info.format == 1 && (info.bitwidth > 24 && info.bitwidth <= 32))	//24(padded) or 32bit int audio
	{
		short *out = (short *)(data + info.dataofs);
		int *in = (int *)(data + info.dataofs);
		size_t samples = info.samples*info.numchannels;
		while(samples --> 0)
		{	//in place size conversion, so we need to do it forwards.
			*out++ = LittleLong(*in++)>>16;	//just drop the least significant bits.
		}
		format = QAF_S16;
	}
#ifdef MIXER_F32
	else if (info.format == 3 && info.bitwidth == 32)	//signed floats
	{
		if (bigendian)
		{
			size_t i = info.samples*info.numchannels;
			float *ptr = (float*)(data + info.dataofs);
			while(i --> 0)
				ptr[i] = LittleFloat(ptr[i]);
		}
		format = QAF_F32;
	}
	else if (info.format == 3 && info.bitwidth == 64)	//signed doubles, converted to floats cos doubles is just silly.
	{
		if (bigendian)
		{
			size_t i = info.samples*info.numchannels;
			qint64_t *in = (qint64_t*)(data + info.dataofs);
			float *out = (short *)(data + info.dataofs);
			union {
				qint64_t i;
				double d;
			} s;
			while(i --> 0)
			{
				s.i = LittleI64(in[i]);
				out[i] = s.d;
			}
		}
		format = QAF_F32;
	}
#else
	else if (info.format == 3 && info.bitwidth == 32)	//signed floats
	{
		short *out = (short *)(data + info.dataofs);
		float *in = (float *)(data + info.dataofs);
		size_t samples = info.samples*info.numchannels;
		int t;
		while(samples --> 0)
		{	//in place size conversion, so we need to do it forwards.
			t = LittleFloat(*in++) * 32767;
			t = bound(-32768, t, 32767);
			*out++ = t;
		}
		format = QAF_S16;
	}
	else if (info.format == 3 && info.bitwidth == 64)	//signed doubles
	{
		short *out = (short *)(data + info.dataofs);
		qint64_t *in = (qint64_t *)(data + info.dataofs);
		union {
			qint64_t i;
			double d;
		} s;
		size_t samples = info.samples*info.numchannels;
		int t;
		while(samples --> 0)
		{	//in place size conversion, so we need to do it forwards.
			s.i = LittleI64(*in++);
			t = s.d * 32767;
			t = bound(-32768, t, 32767);
			*out++ = t;
		}
		format = QAF_S16;
	}
#endif
	else if (info.format == 0x11 && info.bitwidth == 4 && info.blockalign > 4*info.numchannels && info.samples > 0)
	{	//IMA ADPCM (Daikatana's sounds): decoded to 16 bit samples
		qboolean ok;
		size_t len = (info.dataofs < datalen) ? min((size_t)info.datalen, datalen - info.dataofs) : 0;
		short *pcm = BZ_Malloc(sizeof(short) * info.samples * info.numchannels);
		S_DecodeIMAADPCM(data + info.dataofs, len, info.blockalign, info.numchannels, info.samplesperblock, pcm, info.samples);
		ok = ResampleSfx (s, info.rate, info.numchannels, QAF_S16, info.samples, info.loopstart, (qbyte*)pcm);
		BZ_Free(pcm);
		return ok;
	}
	else
	{
		FTE_Give(s->loadstate, SLS_FAILED);
		switch(info.format)
		{
		case 1/*WAVE_FORMAT_PCM*/:
		case 3/*WAVE_FORMAT_IEEE_FLOAT*/:		Con_Printf ("%s has an unsupported width (%i bits).\n", s->name, info.bitwidth); break;
		case 6/*WAVE_FORMAT_ALAW*/:				Con_Printf ("%s uses unsupported a-law format.\n", s->name); break;
		case 7/*WAVE_FORMAT_MULAW*/:			Con_Printf ("%s uses unsupported mu-law format.\n", s->name); break;
		case 0xfffe/*WAVE_FORMAT_EXTENSIBLE*/:
		default:								Con_Printf ("%s has an unsupported format (%#"PRIX16").\n", s->name, info.format); break;
		}
		return false;
	}

	return ResampleSfx (s, info.rate, info.numchannels, format, info.samples, info.loopstart, data + info.dataofs);
}

#ifdef FTE_TARGET_WEB
#if 1
void S_BrowserDecoded (void *ctx, void *dataptr, int frames, int channels, float rate)
{
	sfx_t *sfx = ctx;

	//make sure we were not restarting at the time... FIXME: make stricter?
	extern sfx_t		*known_sfx;
	extern int			num_sfx;
	int id = sfx-known_sfx;
	if (id < 0 || id >= num_sfx || sfx != &known_sfx[id])
		return; //err... don't crash out!

	sfx->loopstart = -1;
	if (dataptr)
	{	//okay, something loaded. woo.
		Z_Free(sfx->decoder.buf);
		sfx->decoder.buf = NULL;
		sfx->decoder.decodedata = NULL;
		ResampleSfx (sfx, rate, channels, QAF_S16, frames, -1, dataptr);
	}
	else
	{
		Con_Printf(CON_WARNING"Failed to decode %s\n", sfx->name);
		FTE_Give(sfx->loadstate, SLS_FAILED);
	}
}
static qboolean QDECL S_LoadBrowserFile (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	struct sfxcache_s *buf;

	if (datalen > 4 && !strncmp(data, "RIFF", 4))
		return false;	//do NOT use this code for wav files. we have no way to read the looping flags which would break things in certain situations. we MUST fall back on our normal loader.

	s->decoder.buf = buf = Z_Malloc(sizeof(*buf)+128);
	//fill with a placeholder
	buf->length = 128;
	buf->speed = snd_speed;
	buf->format = QAF_S8; //something basic
	buf->numchannels=1;
	buf->soundoffset = 0;
	buf->data = (qbyte*)(buf+1);

	s->loopstart = 0; //keep looping silence until it actually loads something.

	return emscriptenfte_pcm_loadaudiofile(s, S_BrowserDecoded, data, datalen, sndspeed);
}
#else
//web browsers contain their own decoding libraries that our openal stuff can use.
static qboolean QDECL S_LoadBrowserFile (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode)
{
	sfxcache_t *sc;
	s->decoder.buf = sc = BZ_Malloc(sizeof(sfxcache_t) + datalen);
	s->loopstart = -1;
	sc->data = (qbyte*)(sc+1);
	sc->length = datalen;
	sc->format = QAF_BLOB;	//ie: not pcm
	sc->speed = sndspeed;
	sc->numchannels = 2;
	sc->soundoffset = 0;
	memcpy(sc->data, data, datalen);

	return true;
}
#endif
#endif

qboolean QDECL S_LoadOVSound (sfx_t *s, qbyte *data, size_t datalen, int sndspeed, qboolean forcedecode);

//highest priority is last.
static struct
{
	S_LoadSound_t loadfunc;
	void *module;
} AudioInputPlugins[10] =
{
#ifdef FTE_TARGET_WEB
	{S_LoadBrowserFile},
#endif
#ifdef AVAIL_OGGVORBIS
	{S_LoadOVSound},
#endif
	{S_LoadWavSound},
#ifdef PACKAGE_DOOMWAD
	{S_LoadDoomSound},
//	{S_LoadDoomSpeakerSound},
#endif
};

qboolean S_RegisterSoundInputPlugin(void *module, S_LoadSound_t loadfnc)
{
	int i;
	for (i = 0; i < sizeof(AudioInputPlugins)/sizeof(AudioInputPlugins[0]); i++)
	{
		if (!AudioInputPlugins[i].loadfunc)
		{
			AudioInputPlugins[i].module = module;
			AudioInputPlugins[i].loadfunc = loadfnc;
			return true;
		}
	}
	return false;
}
void S_UnregisterSoundInputModule(void *module)
{	//unregister all sound handlers for the given module.
	int i;
	for (i = 0; i < sizeof(AudioInputPlugins)/sizeof(AudioInputPlugins[0]); i++)
	{
		if (AudioInputPlugins[i].module == module)
		{
			AudioInputPlugins[i].module = NULL;
			AudioInputPlugins[i].loadfunc = NULL;
		}
	}
}

/*
==============
Streamed sounds

Long sounds were decoded whole at load and resampled to snd_speed into a second copy that stayed in memory. Those are
music: Quake's id1/music/trackNN.wav, ripped from the CD, are 44.1 kHz stereo, 25 to 90 MB, so each track start read
up to 90 MB and kept another 100 MB; an mp3 track (snd_minimp3.c) is some 30 MB decoded. Now a sound that would
decode to PCMSTREAM_MIN_BYTES or more is decoded as it plays: its source fills a window of source frames, and the
mixer gets them resampled as ResampleSfx would have (SND_ResampleStream's macros give output frame n from source
frame (n*infrac)>>16 and, linearly, the next one: nothing carries from frame to frame), so the output is the same
sample for sample. The mixer calls the decoder with the mixer locked.
==============
*/
static usamplepos_t PCMStream_SourceFrame(const pcmstream_t *ps, usamplepos_t n)
{
	usamplepos_t i;
	if (ps->mode == 0)
		i = n;
	else
	{
		if (ps->mode == 1 && n > ps->outmain)
			n = ps->outmain;	//LINEARUPSCALE's last frames repeat the frame its loop ended at
		i = (usamplepos_t)(((quint64_t)n * ps->infrac) >> 16);
	}
	return min(i, ps->srcframes-1);
}

qboolean S_PCMStream_Grow(pcmstream_t *ps, usamplepos_t frames)
{
	short *n;
	if (frames <= ps->srcsize)
		return true;
	frames = max(frames, ps->srcsize*2);
	n = BZ_Realloc(ps->src, frames * ps->channels * sizeof(short));
	if (!n)
		return false;
	ps->src = n;
	ps->srcsize = frames;
	return true;
}

static sfxcache_t *QDECL PCMStream_Decode(sfx_t *sfx, sfxcache_t *buf, ssamplepos_t start, int length)
{
	pcmstream_t *ps = sfx->decoder.buf;
	usamplepos_t n, i, end;
	const short *in, *next;
	short *o;
	int c, f;

	if (!ps || start < 0 || (usamplepos_t)start >= ps->outframes)
		return NULL;	//the end
	end = start + max(length, 1);
	end = min(end, ps->outframes);
	if (end - start > ps->outsize)
	{
		BZ_Free(ps->out);
		ps->out = BZ_Malloc((end - start) * ps->channels * sizeof(short));
		ps->outsize = ps->out?(end - start):0;
		if (!ps->out)
			return NULL;
	}
	if (!ps->fill(ps, PCMStream_SourceFrame(ps, start), min(PCMStream_SourceFrame(ps, end-1) + (ps->mode == 1), ps->srcframes-1)))
		return NULL;

	o = ps->out;
	for (n = start; n < end; n++)
	{
		i = PCMStream_SourceFrame(ps, n);
		in = ps->src + (i - ps->srcstart) * ps->channels;
		if (ps->mode == 1 && n < ps->outmain)
		{	//LINEARUPSCALE(STEREO)'s ((0xFFFF - inaccum)*in[0] + inaccum*in[a frame on]) >> 16, in ints
			f = (int)(((quint64_t)n * ps->infrac) & 0xffff);
			next = (i + 1 < ps->srcframes)?in + ps->channels:in;
			for (c = 0; c < ps->channels; c++)
				*o++ = ((0xFFFF - f)*in[c] + f*next[c]) >> 16;
		}
		else
		{
			for (c = 0; c < ps->channels; c++)
				*o++ = in[c];
		}
	}

	buf->data = (qbyte *)ps->out;
	buf->soundoffset = start;
	buf->length = end - start;
	buf->numchannels = ps->channels;
	buf->speed = ps->outrate;
	buf->format = QAF_S16;
	return buf;
}

static float QDECL PCMStream_Query(sfx_t *sfx, sfxcache_t *buf, char *title, size_t titlesize)
{
	pcmstream_t *ps = sfx->decoder.buf;
	if (!ps)
		return -1;
	if (buf)
	{
		buf->data = NULL;	//not for reading samples
		buf->soundoffset = 0;
		buf->length = ps->outframes;
		buf->numchannels = ps->channels;
		buf->speed = ps->outrate;
		buf->format = QAF_S16;
	}
	if (title && ps->describe)
		ps->describe(ps, title, titlesize);
	return ps->outframes / (float)ps->outrate;
}

//it stopped playing (anywhere): the windows go, the source stays open, so it plays again at once (as a sound loaded
//whole stays in memory); the next fill starts the source over from where it is asked for
static void QDECL PCMStream_Ended(sfx_t *sfx)
{
	pcmstream_t *ps = sfx->decoder.buf;
	if (!ps)
		return;
	BZ_Free(ps->src);
	ps->src = NULL;
	ps->srcsize = 0;
	ps->srccount = 0;
	ps->srcstart = ~(usamplepos_t)0;	//before anything: the source seeks
	BZ_Free(ps->out);
	ps->out = NULL;
	ps->outsize = 0;
}

//it is being purged: everything goes, and it loads again when next played
static void QDECL PCMStream_Close(sfx_t *sfx)
{
	pcmstream_t *ps = sfx->decoder.buf;
	memset(&sfx->decoder, 0, sizeof(sfx->decoder));
	FTE_Give(sfx->loadstate, SLS_NOTLOADED);
	if (ps)
	{
		if (ps->close)
			ps->close(ps);
		BZ_Free(ps->src);
		BZ_Free(ps->out);
		BZ_Free(ps);
	}
}

qboolean S_PCMStream_Setup(pcmstream_t *ps, int rate, int channels, usamplepos_t srcframes)
{
	extern cvar_t snd_linearresample, snd_loadas8bit, snd_loadasstereo;
	double scale;

	memset(ps, 0, sizeof(*ps));
	if (snd_speed <= 0 || snd_loadas8bit.ival || snd_loadasstereo.ival || rate <= 0 || channels < 1 || channels > 2 || !srcframes)
		return false;	//(ResampleSfx would convert them)
	if (srcframes * channels * sizeof(short) < PCMSTREAM_MIN_BYTES)
		return false;

	//how SND_ResampleStream would have resampled it, and its arithmetic to the letter
	if (rate == snd_speed)
		ps->mode = 0;
	else if (rate < snd_speed)
		ps->mode = snd_linearresample.ival?1:2;
	else if (snd_linearresample.ival > 1)
		return false;	//LINEARDOWNSCALE averages across frames
	else
		ps->mode = 2;
	if (ps->mode)
	{
		scale = rate / (double)snd_speed;
		ps->infrac = floor(scale * 65536);
		ps->outmain = (int)((int)srcframes / scale) - ((ps->mode == 1)?(int)floor(1.0 / scale):0);
	}

	ps->channels = channels;
	ps->srcframes = srcframes;
	ps->outrate = snd_speed;
	ps->outframes = srcframes * (snd_speed / (double)rate);	//ResampleSfx's length
	return ps->outframes > 0;
}

void S_PCMStream_Attach(sfx_t *s, pcmstream_t *ps)
{
	s->loopstart = -1;
	s->decoder.buf = ps;
	s->decoder.decodedata = PCMStream_Decode;
	s->decoder.querydata = PCMStream_Query;
	s->decoder.ended = PCMStream_Ended;
	s->decoder.purge = PCMStream_Close;
}

/*
A long 16 bit PCM wav, streamed from its file: WAVSTREAM_READ_FRAMES source frames read at a time. Not for files a
ruleset hashes (never read whole, they could not be checked) or wavs with cue loops (GetWavinfo's).
*/
#define WAVSTREAM_READ_FRAMES	32768	//0.74 s of CD audio
typedef struct
{
	vfsfile_t *file;
	qofs_t dataofs;		//where the samples start
} wavsource_t;

static qboolean WavSource_Fill(pcmstream_t *ps, usamplepos_t first, usamplepos_t last)
{
	wavsource_t *w = ps->ctx;
	size_t framebytes = ps->channels * sizeof(short);
	usamplepos_t count;
	int got;

	if (first >= ps->srcstart && last < ps->srcstart + ps->srccount)
		return true;

	count = max(last - first + 1, WAVSTREAM_READ_FRAMES);
	count = min(count, ps->srcframes - first);
	ps->srccount = 0;
	if (!S_PCMStream_Grow(ps, count))
		return false;
	if (!VFS_SEEK(w->file, w->dataofs + (qofs_t)first * framebytes))
		return false;
	got = VFS_READ(w->file, ps->src, count * framebytes);
	if (got <= 0)
		return false;
	count = got / framebytes;
	COM_SwapLittleShortBlock(ps->src, count * ps->channels);
	ps->srcstart = first;
	ps->srccount = count;
	return last < first + count;
}

static void WavSource_Close(pcmstream_t *ps)
{
	wavsource_t *w = ps->ctx;
	VFS_CLOSE(w->file);
	BZ_Free(w);
}

//true if it set the sound up as a stream of filename; false to load it as before
static qboolean S_LoadWavStream(sfx_t *s, const char *filename)
{
	extern cvar_t snd_ignorecueloops;
	vfsfile_t *f;
	qbyte hdr[40];
	char ext[8];
	qofs_t filelen, pos, chunklen, dataofs = 0, datalen = 0;
	int format = 0, channels = 0, rate = 0, blockalign = 0, bits = 0;
	qboolean havefmt = false, havedata = false;
	pcmstream_t *ps;
	wavsource_t *w;

	COM_FileExtension(filename, ext, sizeof(ext));
	if (Q_strcasecmp(ext, "wav") || Ruleset_FileChecked(s->name))
		return false;

	f = FS_OpenVFS(filename, "rb", FS_GAME);
	if (!f)
		return false;
	filelen = VFS_GETLEN(f);
	if (filelen < PCMSTREAM_MIN_BYTES || VFS_READ(f, hdr, 12) != 12 || memcmp(hdr, "RIFF", 4) || memcmp(hdr+8, "WAVE", 4))
	{
		VFS_CLOSE(f);
		return false;
	}

	//the chunks, as GetWavinfo finds them: a chunk longer than the file is cut at its end, odd ones are padded
	for (pos = 12; pos + 8 <= filelen; pos += 8 + chunklen + ((chunklen & 1) && pos + 8 + chunklen < filelen))
	{
		if (!VFS_SEEK(f, pos) || VFS_READ(f, hdr, 8) != 8)
			break;
		chunklen = hdr[4] | (hdr[5]<<8) | (hdr[6]<<16) | ((quint32_t)hdr[7]<<24);
		if (hdr[7] & 0x80)
			break;	//GetWavinfo stops at a negative length
		chunklen = min(chunklen, filelen - pos - 8);
		if (!memcmp(hdr, "fmt ", 4) && !havefmt && chunklen >= 16)
		{
			if (VFS_READ(f, hdr, min(chunklen, sizeof(hdr))) != (int)min(chunklen, sizeof(hdr)))
				break;
			havefmt = true;
			format = hdr[0] | (hdr[1]<<8);
			channels = hdr[2] | (hdr[3]<<8);
			rate = hdr[4] | (hdr[5]<<8) | (hdr[6]<<16) | (hdr[7]<<24);
			blockalign = hdr[12] | (hdr[13]<<8);
			bits = hdr[14] | (hdr[15]<<8);
			if (format == 0xfffe && chunklen >= 40 && (hdr[16] | (hdr[17]<<8)) >= 22 &&
				!memcmp(hdr+24, "\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 16))
				format = 1;	//WAVE_FORMAT_EXTENSIBLE holding plain pcm
		}
		else if (!memcmp(hdr, "cue ", 4) && chunklen >= 36-8 && !snd_ignorecueloops.ival)
			break;	//a loop point: GetWavinfo's, so loaded whole
		else if (!memcmp(hdr, "data", 4) && !havedata)
		{
			havedata = true;
			dataofs = pos + 8;
			datalen = chunklen;
		}
	}
	ps = NULL;
	w = NULL;
	if (pos + 8 > filelen && havefmt && havedata && format == 1 && bits == 16 && blockalign == channels*2)
	{	//(pos + 8 <= filelen: the walk stopped early, at a cue or a read failing)
		ps = BZ_Malloc(sizeof(*ps));
		w = BZ_Malloc(sizeof(*w));
	}
	if (!ps || !w || !S_PCMStream_Setup(ps, rate, channels, datalen / (2 * max(channels, 1))))
	{
		BZ_Free(ps);
		BZ_Free(w);
		VFS_CLOSE(f);
		return false;
	}
	w->file = f;
	w->dataofs = dataofs;
	ps->ctx = w;
	ps->fill = WavSource_Fill;
	ps->close = WavSource_Close;
	S_PCMStream_Attach(s, ps);
	Con_DPrintf("Streaming %s: %i Hz, %i channels, %.1f s\n", filename, rate, channels, ps->outframes / (double)ps->outrate);
	return true;
}

static void S_LoadedOrFailed (void *ctx, void *ctxdata, size_t a, size_t b)
{
	sfx_t *s = ctx;
	FTE_Give(s->loadstate, a);
}
/*
==============
S_LoadSound
==============
*/

static void S_LoadSoundWorker (void *ctx, void *ctxdata, size_t forcedecode, size_t b)
{
	sfx_t *s = ctx;
	char	namebuffer[256];
	qbyte	*data;
	int i;
	size_t result;
	char *name = s->name;
	size_t filesize;

	s->loopstart = -1;

	if (s->syspath)
	{
		vfsfile_t *f;

		if ((f = VFSOS_Open(name, "rb")))
		{
			filesize = VFS_GETLEN(f);
			data = BZ_Malloc (filesize);
			result = VFS_READ(f, data, filesize);

			if (result != filesize)
				Con_SafePrintf("S_LoadSound() fread: Filename: %s, expected %"PRIuSIZE", result was %"PRIuSIZE"\n", name, filesize, result);

			VFS_CLOSE(f);
		}
		else
		{
			Con_SafePrintf ("Couldn't load %s\n", name);
			COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_FAILED, 0);
			return;
		}
	}
	else
	{
	//Con_Printf ("S_LoadSound: %x\n", (int)stackbuf);
	// load it in
		const char *prefixes[] = {"sound/", "", "sounds/"};	//(sounds/: Daikatana's)
		const char *extensions[] = {
			".wav", 
#ifdef AVAIL_OGGOPUS
			".opus",
#endif
#ifdef AVAIL_OGGVORBIS
			".ogg",
#endif
		};
		char altname[sizeof(namebuffer)];
		char orig[16];
		size_t pre, ex;

		data = NULL;
		filesize = 0;
		if (*name == '*')	//q2 sexed sounds
		{
			//clq2_parsestartsound detects this also, and should not try playing these sounds.
			COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_FAILED, 0);	//the main thread may be waiting for it
			return;
		}

		for (pre = 0; !data && pre < countof(prefixes); pre++)
		{
			if (name[0] == '.' && name[1] == '.' && name[2] == '/')
			{	//someone's being specific. disable prefixes entirely.
				if (pre)
					break;
				//not relative to sound/
				Q_snprintfz(namebuffer, sizeof(namebuffer), "%s", name+3);
			}
			else
				Q_snprintfz(namebuffer, sizeof(namebuffer), "%s%s", prefixes[pre], name);

			if (!forcedecode && S_LoadWavStream(s, namebuffer))
			{	//(a long wav: a music track)
				COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_LOADED, 0);
				return;
			}
			data = FS_LoadMallocFile(namebuffer, &filesize);
			if (data)
				break;
			COM_FileExtension(namebuffer, orig, sizeof(orig));
			COM_StripExtension(namebuffer, altname, sizeof(altname));
			for (ex = 0; ex < countof(extensions); ex++)
			{
				if (!strcmp(orig, extensions[ex]+1))
					continue;
				Q_snprintfz(namebuffer, sizeof(namebuffer), "%s%s", altname, extensions[ex]);
				data = FS_LoadMallocFile(namebuffer, &filesize);
				if (data)
				{
					static float throttletimer;
					Con_ThrottlePrintf(&throttletimer, 1, "S_LoadSound: %s%s requested, but could only find %s\n", prefixes[pre], name, namebuffer);
					break;
				}
			}
		}

		if (data && !Ruleset_FileLoaded(name, data, filesize))
		{
			BZ_Free(data);
			data = NULL;
			filesize = 0;
		}
	}

	if (!data)
	{
		//FIXME: check to see if queued for download.
		if (name[0] == '.' && name[1] == '.' && name[2] == '/')
			Con_DPrintf ("Couldn't load %s\n", name+3);
		else
			Con_DPrintf ("Couldn't load sound/%s\n", name);
		COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_FAILED, 0);
		return;
	}

	for (i = sizeof(AudioInputPlugins)/sizeof(AudioInputPlugins[0])-1; i >= 0; i--)
	{
		if (AudioInputPlugins[i].loadfunc)
		{
			if (AudioInputPlugins[i].loadfunc(s, data, filesize, snd_speed, forcedecode))
			{
				//wake up the main thread in case it decided to wait for us.
				COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_LOADED, 0);
				BZ_Free(data);
				return;
			}
		}
	}

	if (FTE_Take(s->loadstate) != SLS_FAILED)
		Con_Printf ("Format not recognised: %s\n", namebuffer);

	COM_AddWork(WG_MAIN, S_LoadedOrFailed, s, NULL, SLS_FAILED, 0);
	BZ_Free(data);
	return;
}

qboolean S_LoadSound (sfx_t *s, qboolean force)
{
	if (FTE_Take(s->loadstate) == SLS_NOTLOADED && sndcardinfo)
	{
		S_LockMixer();	//its thread is out of the sound before a loader fills it
		FTE_Give(s->loadstate, SLS_LOADING);
		S_UnlockMixer();
		COM_AddWork(WG_LOADER, S_LoadSoundWorker, s, NULL, force, 0);
	}
	if (FTE_Take(s->loadstate) == SLS_FAILED)
		return false;	//it failed to load once before, don't bother trying again.

	return true;	//loaded okay, or still loading
}

/*
===============================================================================

WAV loading

===============================================================================
*/

typedef struct
{
	char	*wavname;
	qbyte	*data_p;
	qbyte 	*iff_end;
	qbyte 	*last_chunk;
	qbyte 	*iff_data;
	int 	iff_chunk_len;
} wavctx_t;

static short GetLittleShort(wavctx_t *ctx)
{
	short val = 0;
	val = *ctx->data_p;
	val = val + (*(ctx->data_p+1)<<8);
	ctx->data_p += 2;
	return val;
}

static int GetLittleLong(wavctx_t *ctx)
{
	int val = 0;
	val = *ctx->data_p;
	val = val + (*(ctx->data_p+1)<<8);
	val = val + (*(ctx->data_p+2)<<16);
	val = val + (*(ctx->data_p+3)<<24);
	ctx->data_p += 4;
	return val;
}

static unsigned int FindNextChunk(wavctx_t *ctx, char *name)
{
	unsigned int dataleft;

	while (1)
	{
		dataleft = ctx->iff_end - ctx->last_chunk;
		if (dataleft < 8)
		{	// didn't find the chunk
			ctx->data_p = NULL;
			return 0;
		}

		ctx->data_p=ctx->last_chunk;
		ctx->data_p += 4;
		dataleft-= 8;
		ctx->iff_chunk_len = GetLittleLong(ctx);
		if (ctx->iff_chunk_len < 0)
		{
			ctx->data_p = NULL;
			return 0;
		}
		if (ctx->iff_chunk_len > dataleft)
		{
			Con_DPrintf ("\"%s\" seems truncated by %i bytes\n", ctx->wavname, ctx->iff_chunk_len-dataleft);
#if 1
			ctx->iff_chunk_len = dataleft;
#else
			ctx->data_p = NULL;
			return 0;
#endif
		}

		dataleft-= ctx->iff_chunk_len;
//		if (iff_chunk_len > 1024*1024)
//			Sys_Error ("FindNextChunk: %i length is past the 1 meg sanity limit", iff_chunk_len);
		ctx->data_p -= 8;
		ctx->last_chunk = ctx->data_p + 8 + ctx->iff_chunk_len;
		if ((ctx->iff_chunk_len&1) && dataleft)
			ctx->last_chunk++;
		if (!Q_strncmp(ctx->data_p, name, 4))
			return ctx->iff_chunk_len;
	}
}

static unsigned int FindChunk(wavctx_t *ctx, char *name)
{
	ctx->last_chunk = ctx->iff_data;
	return FindNextChunk (ctx, name);
}


#if 0
static void DumpChunks(void)
{
	char	str[5];

	str[4] = 0;
	data_p=iff_data;
	do
	{
		memcpy (str, data_p, 4);
		data_p += 4;
		iff_chunk_len = GetLittleLong();
		Con_Printf ("0x%x : %s (%d)\n", (int)(data_p - 4), str, iff_chunk_len);
		data_p += (iff_chunk_len + 1) & ~1;
	} while (data_p < iff_end);
}
#endif

/*
============
GetWavinfo
============
*/
static wavinfo_t GetWavinfo (char *name, qbyte *wav, int wavlength)
{
	extern cvar_t snd_ignorecueloops;
	wavinfo_t	info;
	int		i;
	int		samples;
	int		chunklen;
	wavctx_t ctx;

	memset (&info, 0, sizeof(info));

	if (!wav)
		return info;

	ctx.data_p = NULL;
	ctx.last_chunk = NULL;
	ctx.iff_chunk_len = 0;

	ctx.iff_data = wav;
	ctx.iff_end = wav + wavlength;
	ctx.wavname = name;

// find "RIFF" chunk
	chunklen = FindChunk(&ctx, "RIFF");
	if (chunklen < 4 ||  Q_strncmp(ctx.data_p+8, "WAVE", 4))
	{
		Con_Printf("Missing RIFF/WAVE chunks in %s\n", name);
		return info;
	}

// get "fmt " chunk
	ctx.iff_data = ctx.data_p + 12;
// DumpChunks ();

	chunklen = FindChunk(&ctx, "fmt ");
	if (chunklen < 24-8)
	{
		Con_Printf("Missing/truncated fmt chunk\n");
		return info;
	}
	ctx.data_p += 8;
	info.format = (unsigned short)GetLittleShort(&ctx);

	info.numchannels = (unsigned short)GetLittleShort(&ctx);
	info.rate = GetLittleLong(&ctx);
	ctx.data_p += 4;	//nAvgBytesPerSec
	info.blockalign = (unsigned short)GetLittleShort(&ctx);	//nBlockAlign
	info.bitwidth = (unsigned short)GetLittleShort(&ctx);	//meant to be a multiple of 8, but when its not we will treat it as 'nValidBits' and assume the lower bits are padded to bytes.

	if (info.format == 0x11 && chunklen >= 20)	//IMA ADPCM: cbSize, wSamplesPerBlock
	{
		GetLittleShort(&ctx);
		info.samplesperblock = (unsigned short)GetLittleShort(&ctx);
	}

	if (info.format == 0xfffe)
	{
		if (GetLittleShort(&ctx) >= 22) //cbSize
		{
			ctx.data_p += 2;	//wValidBitsPerSample. don't really care
			ctx.data_p += 4;	//dwChannelMask. don't really care.
			if      (!memcmp(ctx.data_p, "\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 16))
				info.format = 1;	//pcm(regular ints)
			else if (!memcmp(ctx.data_p, "\x03\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 16))
				info.format = 3;	//float
			//else leave it unusable.
			ctx.data_p += 16;	//SubFormat. convert to the real format
		}
	}

// get cue chunk
	chunklen = FindChunk(&ctx, "cue ");
	if (chunklen >= 36-8 && !snd_ignorecueloops.ival)
	{
		ctx.data_p += 32;
		info.loopstart = GetLittleLong(&ctx);
//		Con_Printf("loopstart=%d\n", sfx->loopstart);

	// if the next chunk is a LIST chunk, look for a cue length marker
		chunklen = FindNextChunk (&ctx, "LIST");
		if (chunklen >= 32-8)
		{
			if (!strncmp (ctx.data_p + 28, "mark", 4))
			{	// this is not a proper parse, but it works with cooledit...
				ctx.data_p += 24;
				i = GetLittleLong (&ctx);	// samples in loop
				info.samples = info.loopstart + i;
//				Con_Printf("looped length: %i\n", i);
			}
		}
	}
	else
		info.loopstart = -1;

// find data chunk
	chunklen = FindChunk(&ctx, "data");
	if (!ctx.data_p)
	{
		Con_Printf("Missing data chunk in %s\n", name);
		return info;
	}

	ctx.data_p += 8;
	info.datalen = chunklen;
	if (info.format == 0x11)
	{	//IMA ADPCM: whole blocks (a header per channel, its first sample, then 4 bits a sample), and what a last short
		//block has; the fact chunk's count when there is one (the last block is padded)
		int head = 4*info.numchannels;
		qbyte *data_p = ctx.data_p;
		samples = 0;
		if (info.blockalign > head)
		{
			int spb = info.samplesperblock>0?info.samplesperblock:(info.blockalign-head)*2/info.numchannels + 1;
			int rest = chunklen % info.blockalign;
			info.samplesperblock = spb;
			samples = (chunklen / info.blockalign) * spb + ((rest > head)?(rest-head)*2/info.numchannels + 1:0);
			if (FindChunk(&ctx, "fact") >= 4)
			{
				int fact;
				ctx.data_p += 8;
				fact = GetLittleLong(&ctx);
				if (fact > 0 && fact < samples)
					samples = fact;
			}
		}
		ctx.data_p = data_p;
	}
	else
		samples = (chunklen<<3) / ((info.bitwidth+7)&~7) / info.numchannels;

	if (info.samples)
	{
		if (samples < info.samples)
		{
			info.samples = samples;
			Con_Printf ("Sound %s has a bad loop length\n", name);
		}
	}
	else
		info.samples = samples;

	if (info.loopstart > info.samples)
	{
		Con_Printf ("Sound %s has a bad loop start\n", name);
		info.loopstart = info.samples;
	}

	info.dataofs = ctx.data_p - wav;

	return info;
}
