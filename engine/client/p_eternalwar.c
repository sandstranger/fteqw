/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the included (GNU.txt) GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/*
Eternal War: Shadows of Light's effects: the particles (gl_part.c of its engine, by Tomaz and Xsniper: soft additive smoke,
blood, bubbles and sparks that grow, fade and bounce), the fires made of them, the halos of its projectiles and bolts
(gl_flares.c), the lights of its entities (cl_main.c) and explosions (cl_tent.c). The numbers are all that engine's.
It's the particle system while that game's there (r_part.c); cl_ents.c, cl_tent.c and cl_parse.c ask for the lights.
*/
#include "quakedef.h"

#ifdef HAVE_LEGACY
#include "glquake.h"
#include "shader.h"

extern particleengine_t pe_eternalwar;
extern float r_avertexnormals[162][3];

#define EW_PARTICLES 4096

enum
{	//the four pictures
	EWP_SMOKE,
	EWP_BLOOD,
	EWP_BUBBLE,
	EWP_PARTICLE
};
static const qbyte ewpictures[4][32*32] =
{
	{	//smoke
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,13,29,14,1,0,0,
		0,0,0,0,0,0,0,0,0,0,0,1,12,12,13,15,14,14,12,0,6,15,12,2,1,0,14,36,34,11,0,0,
		0,0,0,0,0,0,0,0,0,0,0,14,32,34,32,38,37,36,34,19,32,42,35,29,13,0,13,39,22,1,0,0,
		0,0,0,0,11,2,0,0,0,7,22,24,35,48,40,45,51,45,50,52,46,44,40,39,12,5,21,29,7,0,0,0,
		0,0,6,17,33,13,0,0,0,15,44,27,35,47,55,67,59,49,55,47,36,34,40,42,24,31,42,35,11,0,0,0,
		0,0,21,43,41,15,0,0,6,26,56,58,42,36,68,78,71,65,57,46,52,53,53,57,51,50,59,47,14,0,0,0,
		0,8,33,42,33,12,0,0,12,39,63,74,56,47,83,85,83,79,58,69,87,81,63,62,62,51,62,54,15,0,0,0,
		0,16,41,40,31,12,0,0,11,26,61,70,68,73,95,109,110,90,73,87,96,86,71,59,55,39,61,60,15,0,0,0,
		0,14,45,49,36,12,6,16,28,34,62,60,65,87,106,122,114,87,75,92,96,88,65,47,39,23,64,70,26,6,0,0,
		0,21,36,45,33,13,24,38,37,49,62,52,62,93,119,127,112,87,80,92,101,84,54,42,30,15,69,83,50,25,0,0,
		0,42,40,36,21,0,11,36,47,55,55,53,64,94,126,136,128,113,88,88,108,95,57,30,35,21,55,94,83,46,28,0,
		0,58,60,47,38,21,13,27,46,42,60,80,83,110,135,139,141,131,115,104,110,107,85,50,64,39,41,61,70,85,82,0,
		0,64,74,68,62,55,49,59,46,34,50,87,104,131,144,148,148,152,152,134,121,122,118,97,91,66,42,58,54,99,91,0,
		0,58,80,84,84,82,78,75,52,46,64,91,120,142,153,166,160,167,169,157,141,143,149,136,112,102,76,88,81,105,70,0,
		0,46,89,96,97,93,80,81,71,70,91,113,136,155,166,169,170,176,172,167,164,162,156,141,129,132,123,112,93,81,31,0,
		0,26,80,95,102,94,73,92,101,94,102,131,150,162,172,174,175,179,173,170,166,161,143,137,141,147,126,107,78,51,19,0,
		0,5,34,86,102,102,97,115,110,96,114,147,163,172,184,184,182,182,177,169,161,156,139,133,138,140,128,120,88,52,16,0,
		0,0,14,73,110,94,111,125,99,88,123,161,174,183,193,194,192,190,186,172,149,131,140,135,122,139,151,134,85,32,6,0,
		0,0,5,33,91,97,110,130,115,94,120,163,180,190,200,201,197,196,192,181,155,123,141,135,119,138,156,137,94,39,9,0,
		0,0,0,20,55,77,89,125,132,123,126,154,181,195,201,201,200,196,191,174,147,118,127,128,124,143,161,105,72,27,1,0,
		0,0,0,14,35,36,34,93,129,137,148,169,188,196,196,197,199,195,187,160,127,106,101,111,127,158,141,75,36,6,0,0,
		0,0,0,1,12,9,15,68,100,133,161,179,184,189,193,197,201,195,182,150,104,81,74,96,121,118,48,17,6,0,0,0,
		0,0,0,0,0,0,12,38,62,99,146,177,176,178,187,197,203,196,174,143,85,68,64,69,68,55,26,4,0,0,0,0,
		0,0,0,0,0,0,1,6,24,68,123,165,166,165,175,187,194,182,161,132,82,65,93,55,42,54,61,19,0,0,0,0,
		0,0,0,0,0,0,0,5,21,63,106,127,147,159,162,162,150,142,139,129,88,74,103,35,13,18,20,7,0,0,0,0,
		0,0,0,0,0,0,0,13,35,54,79,65,98,132,138,138,110,99,111,112,74,60,69,19,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,2,23,48,49,35,44,62,90,102,100,93,102,97,62,25,16,7,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,11,31,41,39,32,11,24,72,84,69,68,100,98,64,14,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,1,25,48,25,12,0,15,56,51,35,53,62,66,62,18,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,6,18,6,0,0,6,16,29,31,40,42,46,27,7,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
	},
	{	//blood
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,82,35,3,4,3,0,0,0,0,0,28,91,101,39,1,0,1,4,1,11,42,28,1,0,0,0,4,41,88,69,0,
		0,42,18,24,45,40,11,0,0,0,0,33,117,146,81,16,4,29,43,26,24,46,34,7,0,0,1,26,88,123,80,0,
		0,2,1,29,74,82,34,1,10,20,12,36,121,144,86,23,15,63,80,55,63,92,83,45,15,20,36,70,98,74,34,0,
		0,0,0,7,48,84,61,20,39,78,57,37,112,131,63,20,32,74,90,76,87,116,117,87,57,71,84,88,63,19,1,0,
		0,0,0,0,16,55,76,58,61,93,77,49,98,124,82,63,82,100,111,110,100,104,115,101,76,74,70,47,16,0,0,0,
		0,0,0,0,0,17,60,86,90,89,87,92,98,103,86,83,101,115,120,123,112,96,98,96,77,60,31,5,0,0,0,0,
		0,0,0,0,0,3,45,90,99,93,108,116,98,90,90,80,77,102,110,107,113,110,103,101,111,102,45,13,10,1,0,0,
		0,0,0,0,1,18,63,99,101,92,101,107,106,116,118,99,86,99,105,104,118,127,126,126,137,119,59,53,53,12,0,0,
		0,0,0,5,30,64,105,122,113,94,83,98,128,142,129,112,110,112,111,115,120,119,119,136,142,103,49,66,67,17,0,0,
		0,0,0,17,73,113,140,148,122,91,76,99,142,151,141,128,127,121,118,124,122,110,106,125,127,91,53,41,29,5,0,0,
		0,0,0,22,90,132,151,143,109,97,95,105,132,146,148,138,134,127,122,125,128,123,115,108,97,91,89,51,20,29,18,0,
		0,0,9,48,103,135,148,111,59,83,108,110,117,128,135,141,139,131,128,127,131,134,120,104,86,76,101,87,60,91,63,0,
		0,0,20,79,121,136,145,105,45,76,118,132,128,127,136,145,136,128,135,140,135,132,123,113,94,74,98,97,64,83,57,0,
		0,0,20,84,122,121,124,121,83,90,122,132,131,139,149,145,133,127,133,136,128,127,125,119,106,89,91,76,31,20,12,0,
		0,0,20,72,113,116,108,117,109,105,117,122,128,139,148,144,137,132,136,132,124,124,130,127,108,87,81,68,41,9,0,0,
		0,2,37,75,100,118,113,108,105,111,117,120,127,131,138,144,138,132,140,139,127,121,135,135,103,83,82,82,65,19,0,0,
		0,6,52,87,89,107,117,114,102,105,114,116,124,130,136,141,135,130,132,133,128,120,127,125,104,92,97,87,50,11,0,0,
		0,8,55,91,85,89,108,119,114,115,119,114,124,144,146,139,134,139,132,130,131,126,116,108,106,115,117,92,41,3,0,0,
		0,2,34,78,77,67,98,130,142,142,134,126,127,144,148,140,134,135,126,124,127,122,117,103,95,119,125,88,31,1,0,0,
		0,0,11,39,52,63,85,112,138,141,138,134,132,137,139,139,134,125,116,112,109,105,104,94,89,112,126,84,21,0,0,0,
		0,0,0,18,46,51,48,70,90,103,113,120,125,129,138,140,130,116,109,111,98,90,94,93,96,110,110,82,44,10,0,0,
		0,0,3,37,53,38,48,54,56,70,89,107,119,128,145,143,132,122,110,102,89,71,84,97,102,105,93,91,84,35,1,0,
		0,0,8,53,77,56,39,43,64,75,92,108,110,118,142,147,146,139,112,93,88,65,74,94,104,104,95,115,112,50,3,0,
		0,1,30,79,88,45,16,47,80,90,105,107,103,100,112,134,151,134,92,99,117,89,81,95,105,92,77,87,70,27,1,0,
		0,4,46,92,90,51,41,75,96,103,98,98,110,105,109,135,162,131,68,101,140,108,86,90,73,38,20,19,12,2,0,0,
		0,3,40,83,79,50,70,101,105,91,76,100,130,140,153,151,135,101,70,99,117,90,77,85,44,3,1,1,0,0,0,0,
		0,0,21,65,74,60,83,95,74,53,76,124,144,164,165,117,60,59,90,85,59,51,49,44,16,10,41,52,32,5,0,0,
		0,0,4,33,60,65,69,61,26,20,76,127,132,132,103,44,8,25,49,41,15,17,13,3,0,19,79,112,86,37,5,0,
		8,5,0,4,16,20,19,15,3,4,33,68,80,64,32,5,0,1,4,3,0,0,0,0,0,11,55,96,109,73,17,0,
		0,28,1,0,0,0,0,0,0,0,1,11,18,11,1,0,0,0,0,0,0,0,0,0,0,1,11,40,74,63,17,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
	},
	{	//bubble
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,2,5,9,17,28,39,50,58,63,65,63,62,63,65,65,61,54,45,34,22,12,7,3,1,0,0,0,0,
		0,0,0,3,5,12,24,40,55,64,64,57,49,40,30,29,30,36,48,55,63,66,61,47,32,17,8,4,2,0,0,0,
		0,0,3,7,15,28,45,62,62,49,36,30,25,21,15,14,14,16,20,24,32,44,60,67,56,36,22,11,5,1,0,0,
		0,2,7,17,34,53,65,56,39,44,57,58,48,35,27,21,21,21,21,21,21,22,30,48,66,61,43,24,11,4,1,0,
		0,5,12,32,55,64,51,51,87,127,132,104,69,45,32,27,26,27,27,27,26,25,23,26,42,62,63,44,22,8,4,0,
		0,11,25,49,66,46,56,128,196,211,171,113,68,43,33,30,30,31,32,32,31,30,27,25,24,35,62,61,36,17,7,0,
		0,21,44,64,55,55,136,219,244,218,151,90,55,39,33,33,34,35,36,36,35,34,32,29,26,23,43,66,55,33,13,0,
		0,34,60,58,43,111,212,246,227,171,106,63,43,36,35,36,38,39,39,39,39,38,35,33,30,25,26,48,67,48,22,0,
		0,48,65,42,64,167,235,226,175,112,68,46,38,36,38,39,41,43,42,42,41,40,38,36,32,28,23,30,60,61,34,0,
		0,59,57,35,89,174,200,164,110,68,47,40,38,39,42,44,45,45,45,45,44,42,40,38,34,30,25,22,45,66,45,0,
		0,65,46,36,91,138,134,99,65,47,39,38,41,44,46,48,49,49,49,48,46,43,42,39,35,32,26,20,33,63,54,0,
		0,64,34,35,73,91,80,59,45,39,39,41,44,48,50,52,52,52,51,50,48,45,42,39,36,32,28,22,24,55,61,0,
		0,62,28,30,51,56,49,41,37,38,40,44,48,51,54,56,56,55,54,52,48,46,43,39,36,32,27,22,20,48,65,0,
		0,53,20,23,35,37,36,35,36,39,43,48,51,54,58,59,59,58,56,52,48,45,43,39,36,31,26,21,17,36,64,0,
		0,49,15,18,28,30,31,34,37,41,45,49,52,56,60,62,61,59,56,52,49,45,42,39,35,30,26,21,14,30,63,0,
		0,49,15,16,24,27,31,35,39,43,47,50,53,57,61,62,61,59,55,52,48,45,40,37,33,30,28,22,14,29,62,0,
		0,51,18,17,24,28,33,37,40,43,47,51,54,57,59,60,60,57,54,51,47,43,38,36,34,34,32,26,15,30,63,0,
		0,59,26,18,24,30,34,38,41,43,47,50,53,55,57,57,57,54,51,48,45,40,38,37,39,43,42,33,19,40,66,0,
		0,65,33,19,25,30,34,37,41,43,47,50,52,53,54,54,53,51,48,44,41,39,39,44,55,65,63,41,23,49,63,0,
		0,66,43,20,24,29,33,37,41,43,46,48,49,51,51,50,49,47,44,41,39,40,48,64,87,103,89,47,28,57,58,0,
		0,62,54,24,22,28,33,37,40,41,44,45,46,47,47,47,45,42,40,39,40,48,68,103,138,148,106,45,34,64,50,0,
		0,53,64,36,22,27,31,35,38,40,42,43,44,43,44,43,41,39,38,40,48,70,110,162,198,178,99,36,49,64,39,0,
		0,41,65,53,26,23,28,32,36,39,40,41,42,41,40,39,37,37,38,46,67,107,167,219,228,161,65,36,63,55,28,0,
		0,28,53,66,46,25,25,30,33,35,37,37,38,37,37,36,35,36,42,60,96,152,213,235,192,98,42,55,63,40,17,0,
		0,16,34,58,66,37,23,25,29,32,33,33,34,33,33,32,33,37,49,76,122,175,208,182,106,43,50,65,45,24,10,0,
		0,8,18,40,64,59,37,25,24,26,29,29,29,29,29,29,30,37,55,83,118,142,131,84,44,44,65,53,28,12,5,0,
		0,4,9,24,44,63,65,46,26,22,22,24,25,25,24,24,27,33,46,63,74,68,47,37,54,66,55,34,15,6,2,0,
		0,1,5,11,24,40,58,66,54,36,25,21,19,19,18,17,19,22,27,31,30,30,41,58,64,49,32,17,7,3,0,0,
		0,0,1,5,10,19,35,53,65,65,55,43,33,26,19,17,17,20,28,34,46,57,66,60,44,26,14,7,3,0,0,0,
		0,0,0,1,4,7,15,28,41,54,63,66,65,60,51,50,50,54,62,65,64,59,47,34,21,11,6,2,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
	},
	{	//particle
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,1,4,5,3,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,1,2,4,7,13,16,13,8,5,3,1,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,3,7,9,12,18,26,30,27,21,15,11,8,4,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,3,9,17,22,26,31,37,42,40,36,29,25,19,11,5,2,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,2,7,17,28,34,38,43,52,59,57,52,45,39,33,26,16,7,1,0,0,0,0,0,0,0,0,
		0,0,0,0,0,1,6,15,26,36,45,53,62,73,80,80,73,65,56,47,38,29,17,6,1,0,0,0,0,0,0,0,
		0,0,0,0,1,4,13,25,34,45,59,73,86,98,106,104,96,86,74,61,51,40,29,14,4,0,0,0,0,0,0,0,
		0,0,0,0,3,10,22,32,43,57,76,97,117,132,141,138,126,111,93,77,63,50,38,24,10,2,0,0,0,0,0,0,
		0,0,0,0,6,15,28,38,52,70,94,123,155,179,191,188,170,143,117,94,75,60,46,33,18,5,0,0,0,0,0,0,
		0,0,0,2,7,21,33,45,61,82,112,152,196,226,237,234,217,184,146,114,88,68,52,39,24,8,1,0,0,0,0,0,
		0,0,0,4,12,26,38,52,70,96,134,183,228,250,255,253,246,220,175,131,98,76,57,43,27,10,2,0,0,0,0,0,
		0,0,0,5,16,29,41,57,78,107,153,208,246,255,255,255,254,240,197,143,105,80,60,44,28,10,2,0,0,0,0,0,
		0,0,0,6,18,32,45,63,85,117,163,218,250,255,255,255,255,245,205,151,109,82,61,44,29,11,2,0,0,0,0,0,
		0,0,2,10,25,37,51,69,89,118,158,208,244,255,255,255,253,238,196,147,109,82,61,44,29,11,2,0,0,0,0,0,
		0,0,4,14,28,37,50,64,81,105,136,179,221,244,250,248,237,211,170,130,100,77,58,43,28,10,1,0,0,0,0,0,
		0,0,3,10,21,31,40,53,67,86,112,145,183,210,218,212,196,169,137,109,86,68,52,38,23,7,0,0,0,0,0,0,
		0,0,0,3,10,22,34,43,54,69,90,116,142,158,161,157,145,128,110,90,73,58,44,31,16,3,0,0,0,0,0,0,
		0,0,0,0,4,14,26,35,43,55,72,92,109,115,115,113,107,99,88,74,60,48,36,21,8,1,0,0,0,0,0,0,
		0,0,0,0,1,7,15,24,33,43,57,72,83,86,86,85,83,78,70,60,48,37,25,10,2,0,0,0,0,0,0,0,
		0,0,0,0,0,1,6,13,24,33,43,53,60,63,63,64,62,58,51,44,35,25,13,4,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,1,6,14,24,31,39,43,43,43,44,43,40,35,30,22,12,4,1,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,1,5,11,19,27,30,29,29,30,29,25,21,15,8,4,1,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,1,3,8,14,16,16,14,15,14,11,7,4,2,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,2,4,5,5,4,5,4,3,1,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
	},
};

typedef struct ewparticle_s
{
	struct ewparticle_s *next;
	vec3_t org;
	vec3_t vel;
	vec3_t rgb;
	float die;
	float alpha;		//0 to 255
	float fade;			//a second
	float scale;
	float growth;		//a second
	float gravity;
	float bounce;		//0 = gone at a wall
	qbyte picture;
	qboolean dryonly;	//gone in a liquid
} ewparticle_t;
static ewparticle_t *ewparticles, *ewactive, *ewfree;
static shader_t *ewshader, *ewhaloshader;
static double ewoldtime;

#define EWGRAVITY movevars.gravity

static ewparticle_t *EWPart_Add(int picture, const vec3_t org, float r, float g, float b, float alpha, float fade, float scale, float growth, float gravity, float life)
{
	ewparticle_t *p = ewfree;
	if (!p)
		return NULL;
	ewfree = p->next;
	p->next = ewactive;
	ewactive = p;
	VectorCopy(org, p->org);
	VectorClear(p->vel);
	p->rgb[0] = SRGBf(r/255.0f);
	p->rgb[1] = SRGBf(g/255.0f);
	p->rgb[2] = SRGBf(b/255.0f);
	p->picture = picture;
	p->alpha = alpha;
	p->fade = fade;
	p->scale = scale;
	p->growth = growth;
	p->gravity = gravity;
	p->die = cl.time + life;
	p->bounce = 0;
	p->dryonly = false;
	return p;
}
static ewparticle_t *EWPart_AddPal(int picture, const vec3_t org, int colour, float alpha, float fade, float scale, float growth, float gravity, float life)
{
	const qbyte *pal = host_basepal + (colour&255)*3;
	return EWPart_Add(picture, org, pal[0], pal[1], pal[2], alpha, fade, scale, growth, gravity, life);
}
static unsigned int EWPart_Contents(const vec3_t org)
{
	if (!cl.worldmodel || cl.worldmodel->loadstate != MLS_LOADED)
		return FTECONTENTS_EMPTY;
	return cl.worldmodel->funcs.PointContents(cl.worldmodel, NULL, org);
}
#define EWWET (FTECONTENTS_WATER|FTECONTENTS_SLIME|FTECONTENTS_LAVA|FTECONTENTS_SKY)	//(all but its empty and solid)
//the cube of -16 to 15 around an explosion, and a speed of up to 256 each way
static void EWPart_Burst(ewparticle_t *p)
{
	int i;
	for (i = 0; i < 3; i++)
	{
		p->org[i] += (rand()&31) - 16;
		p->vel[i] = (rand()&511) - 256;
	}
}
static void EWPart_BubbleBurst(const vec3_t org, float r, float g, float b, float scale)
{
	ewparticle_t *p = EWPart_Add(EWP_BUBBLE, org, r, g, b, 200, 0, scale, 0, 0, 5);
	if (p)
		EWPart_Burst(p);
}

//colour: NULL = fire's
static void EWPart_Explosion(const vec3_t org, const float *colour)
{
	const qboolean wet = !!(EWPart_Contents(org) & EWWET);
	ewparticle_t *p;
	int i, j;
	for (i = 0; i < 64; i++)
	{
		if (colour)
			p = EWPart_Add(EWP_SMOKE, org, colour[0], colour[1], colour[2], 200, -196, 2, 16, 0, 5);
		else
			p = EWPart_Add(EWP_SMOKE, org, 255, rand()&255, 0, 200, -196, 2, 16, 0, 5);
		if (!p)
			return;
		for (j = 0; j < 3; j++)
		{
			p->org[j] += (rand()&31) - 16;
			p->vel[j] = (rand()&31) - 16;
		}
		p->dryonly = true;
	}
	for (i = 0; i < 256; i++)
	{
		if (wet)
		{
			if (colour)
				EWPart_BubbleBurst(org, colour[0], colour[1], colour[2], (rand()&3)+1);
			else
				EWPart_BubbleBurst(org, 127, 127, 255, (rand()&3)+1);
			continue;
		}
		if (colour)
			p = EWPart_Add(EWP_PARTICLE, org, colour[0], colour[1], colour[2], 200, -128, (rand()&3)+1, -2, -0.5*EWGRAVITY, 5);
		else
			p = EWPart_Add(EWP_PARTICLE, org, 255, rand()&255, 0, 200, -128, (rand()&3)+1, -2, -0.5*EWGRAVITY, 5);
		if (!p)
			return;
		EWPart_Burst(p);
		p->bounce = 1.5;
		p->dryonly = true;
	}
}
void CLEW_ColouredExplosion(const vec3_t org, const vec3_t colour)
{
	const qboolean wet = !!(EWPart_Contents(org) & EWWET);
	ewparticle_t *p;
	vec3_t c;
	int i;
	if (pe != &pe_eternalwar)
		return;
	VectorScale(colour, 255, c);
	EWPart_Explosion(org, c);
	for (i = 0; i < 384; i++)
	{
		if (wet)
		{
			EWPart_BubbleBurst(org, c[0], c[1], c[2], (rand()&3)+1);
			continue;
		}
		p = EWPart_Add(EWP_PARTICLE, org, c[0], c[1], c[2], 200, -128, (rand()&3)+1, -2, -0.5*EWGRAVITY, 5);
		if (!p)
			return;
		EWPart_Burst(p);
		p->dryonly = true;
	}
}
static void EWPart_Effect(const vec3_t org, const float *dir, int colour, int count)
{
	ewparticle_t *p;
	int i, j;
	if (count == 128)
	{	//an explosion's
		const qboolean wet = !!(EWPart_Contents(org) & EWWET);
		for (i = 0; i < count; i++)
		{
			if (wet)
			{
				EWPart_BubbleBurst(org, 127, 127, 255, 2);
				continue;
			}
			p = EWPart_Add(EWP_PARTICLE, org, 255, 243, 147, 200, -128, 2, -2, -0.5*EWGRAVITY, 5);
			if (!p)
				return;
			EWPart_Burst(p);
			p->dryonly = true;
		}
		return;
	}
	for (i = 0; i < count; i++)
	{
		p = EWPart_AddPal(EWP_BLOOD, org, colour + (rand()&3), 200, -64, 2, 0, -0.5*EWGRAVITY, 5);
		if (!p)
			return;
		for (j = 0; j < 3; j++)
		{
			p->org[j] += (rand()&15) - 8;
			p->vel[j] = dir?dir[j]*15:0;
		}
	}
}
static void EWPart_SparkShower(const vec3_t org)
{
	const qboolean wet = !!(EWPart_Contents(org) & EWWET);
	ewparticle_t *p;
	int i, j;
	if (!wet)
	{
		p = EWPart_Add(EWP_SMOKE, org, 187, 187, 187, 200, -255, 2, 16, 0, 5);
		if (!p)
			return;
		for (j = 0; j < 3; j++)
			p->vel[j] = (rand()&7) - 4;
		p->dryonly = true;
	}
	for (i = 0; i < 10; i++)
	{
		if (wet)
			p = EWPart_Add(EWP_BUBBLE, org, 127, 127, 255, 200, 0, (rand()&3)+1, 0, 0, 5);
		else
			p = EWPart_Add(EWP_PARTICLE, org, 255, 243, 147, 200, -128, (rand()&3)+1, -2, -0.5*EWGRAVITY, 5);
		if (!p)
			return;
		for (j = 0; j < 3; j++)
		{
			p->org[j] += (rand()&7) - 4;
			p->vel[j] = (rand()&127) - 64;
		}
		if (!wet)
		{
			p->bounce = 1.5;
			p->dryonly = true;
		}
	}
}
static void EWPart_LavaSplash(const vec3_t org)
{
	ewparticle_t *p;
	int i, j;
	for (i = -16; i < 16; i++)
		for (j = -16; j < 16; j++)
		{
			p = EWPart_Add(EWP_PARTICLE, org, 163, 39, 11, 255, -64, 5, 0, -0.1*EWGRAVITY, 10);
			if (!p)
				return;
			VectorSet(p->vel, (rand()&7) + j*8, (rand()&7) + i*8, 256);
			p->org[0] += (rand()&7) + j*8;
			p->org[1] += (rand()&7) + i*8;
			p->org[2] += rand()&63;
		}
}
static void EWPart_TeleportSplash(const vec3_t org)
{
	ewparticle_t *p;
	int i, j, k;
	for (i = -16; i < 16; i += 4)
		for (j = -16; j < 16; j += 4)
			for (k = -24; k < 32; k += 4)
			{
				p = EWPart_Add(EWP_PARTICLE, org, 255, 255, 255, 200, -255, 2, 0, -0.05*EWGRAVITY, 1);
				if (!p)
					return;
				p->org[0] += i + (rand()&7);
				p->org[1] += j + (rand()&7);
				p->org[2] += k + (rand()&7);
				VectorSet(p->vel, i*2 + (rand()&31) - 16, j*2 + (rand()&31) - 16, k*2 + (rand()&31) + 24);
			}
}
static void EWPart_BrightField(const vec3_t org)
{
	static vec2_t spin[128];
	ewparticle_t *p;
	int i;
	if (!spin[0][0])
		for (i = 0; i < countof(spin); i++)
			Vector2Set(spin[i], 0.01 + (rand()&255)*0.01, (rand()&255)*0.01);
	for (i = 0; i < countof(spin); i++)
	{
		float yaw = cl.time*spin[i][0], pitch = cl.time*spin[i][1];
		p = EWPart_Add(EWP_PARTICLE, org, 255, 255, 255, 200, 0, 2, 0, 0, 0.01);
		if (!p)
			return;
		p->org[0] += r_avertexnormals[i][0]*64 + cos(pitch)*cos(yaw)*16;
		p->org[1] += r_avertexnormals[i][1]*64 + cos(pitch)*sin(yaw)*16;
		p->org[2] += r_avertexnormals[i][2]*64 - sin(pitch)*16;
	}
}
//its lines of particles go on past the end for as much again
static void EWPart_Line(const vec3_t start, const vec3_t end, float r, float g, float b, float fade, float scale, float growth, float life)
{
	vec3_t dir, pos;
	float len;
	VectorCopy(start, pos);
	VectorSubtract(end, start, dir);
	for (len = VectorNormalize(dir); len > 0; len--)
	{
		if (!EWPart_Add(EWP_PARTICLE, pos, r, g, b, 255, fade, scale, growth, 0, life))
			return;
		VectorMA(pos, 2, dir, pos);
	}
}
//whether the next of an effect that throws one now and then is due. A key's 0 when it's new.
static qboolean EWPart_Due(trailkey_t *tk, float interval)
{
	float next;
	if (!tk)
		return true;
	memcpy(&next, tk, sizeof(next));
	if (*tk && cl.time <= next && next <= cl.time+2)
		return false;
	next = cl.time + interval;
	memcpy(tk, &next, sizeof(next));
	return true;
}
static void EWPart_RocketTrail(const vec3_t start, trailkey_t *tk)
{
	const unsigned int contents = EWPart_Contents(start);
	ewparticle_t *p;
	if ((contents & (FTECONTENTS_SKY|FTECONTENTS_LAVA)) || !EWPart_Due(tk, 0.01))
		return;
	if (contents & EWWET)
	{
		if ((p = EWPart_Add(EWP_BUBBLE, start, 127, 127, 255, 200, 0, (rand()&3)+1, 0, 0, 10)))
			p->vel[2] = 20;
	}
	else if ((p = EWPart_Add(EWP_SMOKE, start, 187, 187, 187, 255, -255, 2, 16, 0, 10)))
		VectorSet(p->vel, (rand()&15) - 8, (rand()&15) - 8, (rand()&31) + 15);
}
static void EWPart_Shed(ewparticle_t *p)
{
	int j;
	if (!p)
		return;
	for (j = 0; j < 3; j++)
	{
		p->vel[j] = (rand()&15) - 8;
		p->org[j] += (rand()&3) - 2;
	}
}
//its flames: fire, or blue. big: fire2.mdl's and fire3.mdl's second frame.
static void EWPart_Fire(const vec3_t org, qboolean blue, qboolean low, qboolean big, trailkey_t *tk)
{
	ewparticle_t *p;
	vec3_t pos;
	if (!EWPart_Due(tk, 0.05))
		return;
	VectorCopy(org, pos);
	pos[2] += low?-2:4;
	p = EWPart_Add(EWP_PARTICLE, pos, blue?79:227, 151, blue?227:79, 128, -128, big?30:10, big?-4:-2, (big?0.1:0.05)*EWGRAVITY, 5);
	if (!p)
		return;
	if (big)
		VectorSet(p->vel, (rand()&7) - 4, (rand()&7) - 4, 0);
	else
		VectorSet(p->vel, (rand()&3) - 2, (rand()&3) - 2, 0);
}
//progs/fire*.mdl burn. Returns true for those that are nothing but their flames.
qboolean CLEW_ModelFire(const model_t *mod, int frame, const vec3_t org, trailkey_t *tk)
{
	if (!mod || strncmp(mod->name, "progs/fire", 10))
		return false;
	if (!strcmp(mod->name, "progs/fire.mdl"))
	{
		if (!cl.paused && pe == &pe_eternalwar)
			EWPart_Fire(org, false, false, false, tk);
		return false;
	}
	if (!strcmp(mod->name, "progs/fire2.mdl") || !strcmp(mod->name, "progs/fire3.mdl"))
	{
		if (!cl.paused && pe == &pe_eternalwar)
			EWPart_Fire(org, mod->name[10] == '3', true, frame != 0, tk);
		return true;
	}
	return false;
}

//the engine's side
enum
{
	EWE_INVALID,
	EWE_SPARKS,
	EWE_WIZSPIKE,
	EWE_KNIGHTSPIKE,
	EWE_EXPLOSION,
	EWE_LAVASPLASH,
	EWE_TELEPORT,
	EWE_BRIGHTFIELD,

	EWT_ROCKET,
	EWT_BLOOD,
	EWT_TRACER,
	EWT_TRACER2,
	EWT_VOOR,
};
static const struct
{
	const char *name;
	int type;
} ewnames[] =
{
	{"te_gunshot",		EWE_SPARKS},
	{"te_spike",		EWE_SPARKS},
	{"te_superspike",	EWE_SPARKS},
	{"te_wizspike",		EWE_WIZSPIKE},
	{"te_knightspike",	EWE_KNIGHTSPIKE},
	{"te_explosion",	EWE_EXPLOSION},
	{"te_tarexplosion",	EWE_EXPLOSION},
	{"te_lavasplash",	EWE_LAVASPLASH},
	{"te_teleport",		EWE_TELEPORT},
	{"ef_brightfield",	EWE_BRIGHTFIELD},
	{"tr_rocket",		EWT_ROCKET},
	{"tr_grenade",		EWT_ROCKET},
	{"tr_blood",		EWT_BLOOD},
	{"tr_slightblood",	EWT_BLOOD},
	{"tr_wizspike",		EWT_TRACER},
	{"tr_knightspike",	EWT_TRACER2},
	{"tr_vorespike",	EWT_VOOR},
};
static int PEW_FindParticleType(const char *name)
{
	int i;
	for (i = 0; i < countof(ewnames); i++)
		if (!stricmp(ewnames[i].name, name))
			return ewnames[i].type;
	return P_INVALID;
}
static qboolean PEW_Query(int type, int body, char *outstr, int outstrlen)
{
	int i;
	if (body == 0)
		for (i = 0; i < countof(ewnames); i++)
			if (ewnames[i].type == type)
			{
				Q_strncpyz(outstr, ewnames[i].name, outstrlen);
				return true;
			}
	return false;
}
static int PEW_RunParticleEffectState(vec3_t org, vec3_t dir, float count, int typenum, trailkey_t *tk)
{
	switch (typenum)
	{
	case EWE_SPARKS:		EWPart_SparkShower(org);			break;
	case EWE_WIZSPIKE:		EWPart_Effect(org, NULL, 20, 30);	break;
	case EWE_KNIGHTSPIKE:	EWPart_Effect(org, NULL, 226, 20);	break;
	case EWE_EXPLOSION:		EWPart_Explosion(org, NULL);		break;
	case EWE_LAVASPLASH:	EWPart_LavaSplash(org);				break;
	case EWE_TELEPORT:		EWPart_TeleportSplash(org);			break;
	case EWE_BRIGHTFIELD:	EWPart_BrightField(org);			break;
	default:
		return 1;
	}
	return 0;
}
static int PEW_RunParticleEffectTypeString(vec3_t org, vec3_t dir, float count, char *name)
{
	return PEW_RunParticleEffectState(org, dir, count, PEW_FindParticleType(name), NULL);
}
static int PEW_ParticleTrail(vec3_t startpos, vec3_t end, int type, float timestep, int dlkey, vec3_t dlaxis[3], trailkey_t *tk)
{
	switch (type)
	{
	case EWT_ROCKET:
		EWPart_RocketTrail(startpos, tk);
		break;
	case EWT_BLOOD:
		if (EWPart_Due(tk, 0.05))
			EWPart_Shed(EWPart_AddPal(EWP_BLOOD, startpos, 68 + (rand()&3), 200, -128, 4, 0, -0.5*EWGRAVITY, 10));
		break;
	case EWT_TRACER:
		EWPart_Line(startpos, end, 0, 255, 0, -512, 5, 0, 5);
		break;
	case EWT_TRACER2:
		EWPart_Fire(end, true, true, false, tk);
		EWPart_Line(startpos, end, 79, 151, 227, -1024, 7, 2, 5);
		break;
	case EWT_VOOR:
		if (EWPart_Due(tk, 0.05))
			EWPart_Shed(EWPart_Add(EWP_PARTICLE, startpos, 187, 115, 159, 200, -128, 5, 0, -0.05*EWGRAVITY, 5));
		break;
	default:
		return 1;
	}
	return 0;
}
//the bolts of TE_LIGHTNING2
void CLEW_LightningTrail(const vec3_t start, const vec3_t end)
{
	if (pe == &pe_eternalwar)
		EWPart_Line(start, end, 0, 0, 255, -512, 3, 0, 1);
}
static void PEW_RunParticleWeather(vec3_t minb, vec3_t maxb, vec3_t dir, float count, int colour, char *efname)
{
}
static void PEW_RunParticleCube(int ptype, vec3_t minb, vec3_t maxb, vec3_t dir_min, vec3_t dir_max, float count, int colour, qboolean gravity, float jitter)
{
}
static void PEW_RunParticleEffect(vec3_t org, vec3_t dir, int color, int count)
{
	EWPart_Effect(org, dir, color, count);
}
static void PEW_RunParticleEffect2(vec3_t org, vec3_t dmin, vec3_t dmax, int color, int effect, int count)
{
}
static void PEW_RunParticleEffect3(vec3_t org, vec3_t box, int color, int effect, int count)
{
}
static void PEW_RunParticleEffect4(vec3_t org, float radius, int color, int effect, int count)
{
}
static void PEW_RunParticleEffectPalette(const char *nameprefix, vec3_t org, vec3_t dir, int color, int count)
{
	EWPart_Effect(org, dir, color, count);
}
static void PEW_ParticleTrailIndex(vec3_t start, vec3_t end, int type, float timestep, int color, int crnd, trailkey_t *tk)
{
}
static void PEW_DelinkTrailstate(trailkey_t *tk)
{
	*tk = trailkey_null;
}
static void PEW_ClearParticles(void)
{
	int i;
	ewactive = NULL;
	ewfree = ewparticles;
	for (i = 0; i < EW_PARTICLES-1; i++)
		ewparticles[i].next = &ewparticles[i+1];
	ewparticles[EW_PARTICLES-1].next = NULL;
	ewoldtime = cl.time;
}
static qboolean PEW_InitParticles(void)
{
	qbyte *rgba = Z_Malloc(64*64*4);
	texid_t tex;
	int x, y;
	//(the pictures' first index went into its texture's rows)
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++)
		{
			qbyte *out = rgba + (y*64 + x)*4;
			out[0] = out[1] = out[2] = 255;
			out[3] = ewpictures[(y>=32)*2 + (x>=32)][(y&31)*32 + (x&31)];
		}
	tex = Image_GetTexture("*particles_eternalwar", NULL, IF_CLAMP|IF_LINEAR|IF_NOPICMIP|IF_NOREPLACE, rgba, NULL, 64, 64, TF_RGBA32);
	Z_Free(rgba);
	ewshader = R_RegisterShader("particles_eternalwar", SUF_NONE,
		"{\n"
			"program defaultsprite\n"
			"cull disable\n"
			"surfaceparm nodlight\n"
			"surfaceparm noshadows\n"
			"{\n"
				"map $diffuse\n"
				"rgbgen vertex\n"
				"alphagen vertex\n"
				"blendfunc gl_src_alpha gl_one\n"
			"}\n"
		"}\n");
	ewshader->defaulttextures->base = tex;
	ewhaloshader = R_RegisterShader("halo_eternalwar", SUF_NONE,
		"{\n"
			"program defaultfill\n"
			"cull disable\n"
			"surfaceparm nodlight\n"
			"surfaceparm noshadows\n"
			"nofog\n"
			"{\n"
				"map $whiteimage\n"
				"rgbgen vertex\n"
				"alphagen vertex\n"
				"blendfunc gl_one gl_one\n"
			"}\n"
		"}\n");
	ewparticles = BZ_Malloc(sizeof(*ewparticles)*EW_PARTICLES);
	PEW_ClearParticles();
	return true;
}
static void PEW_ShutdownParticles(void)
{
	BZ_Free(ewparticles);
	ewparticles = ewactive = ewfree = NULL;
	ewshader = ewhaloshader = NULL;
}
static void EWPart_Move(float frametime)
{
	ewparticle_t *p, **link;
	unsigned int contents;
	vec3_t old;
	trace_t trace;
	qboolean gone;
	for (link = &ewactive; (p = *link); )
	{
		gone = p->die < cl.time;
		if (!gone)
		{
			VectorCopy(p->org, old);
			VectorMA(p->org, frametime, p->vel, p->org);
			p->alpha += frametime*p->fade;
			p->scale += frametime*p->growth;
			gone = p->alpha <= 0 || p->scale <= 0;
		}
		if (!gone)
		{
			contents = EWPart_Contents(p->org);
			if (contents & FTECONTENTS_SKY)
				gone = true;
			else if (contents & FTECONTENTS_SOLID)
				gone = !p->bounce;
			else if (contents & EWWET)
				gone = p->dryonly;
			else
				gone = p->picture == EWP_BUBBLE;
		}
		if (!gone)
		{
			p->vel[2] += frametime*p->gravity;
			if (p->picture == EWP_BUBBLE)
				VectorSet(p->vel, (rand()&15) - 8, (rand()&15) - 8, (rand()&31) + 64);
			if (p->bounce && cl.worldmodel && cl.worldmodel->loadstate == MLS_LOADED &&
				cl.worldmodel->funcs.NativeTrace(cl.worldmodel, 0, PE_FRAMESTATE, NULL, old, p->org, vec3_origin, vec3_origin, false, MASK_WORLDSOLID, &trace) && trace.fraction < 1)
			{
				VectorCopy(trace.endpos, p->org);
				VectorMA(p->vel, -DotProduct(p->vel, trace.plane.normal)*p->bounce, trace.plane.normal, p->vel);
				gone = DotProduct(p->vel, p->vel) < 0.03;
			}
		}
		if (gone)
		{
			*link = p->next;
			p->next = ewfree;
			ewfree = p;
			continue;
		}
		link = &p->next;
	}
}
static scenetris_t *EWPart_Batch(shader_t *shader, int verts, int indexes)
{
	scenetris_t *t;
	if (cl_numstris == cl_maxstris)
	{
		cl_maxstris += 8;
		cl_stris = BZ_Realloc(cl_stris, sizeof(*cl_stris)*cl_maxstris);
	}
	t = &cl_stris[cl_numstris++];
	t->shader = shader;
	t->flags = BEF_NODLIGHT|BEF_NOSHADOWS;
	t->firstidx = cl_numstrisidx;
	t->firstvert = cl_numstrisvert;
	t->numvert = 0;
	t->numidx = 0;
	if (cl_numstrisvert+verts > cl_maxstrisvert)
		cl_stris_ExpandVerts(cl_numstrisvert+verts);
	if (cl_numstrisidx+indexes > cl_maxstrisidx)
	{
		cl_maxstrisidx = cl_numstrisidx+indexes;
		cl_strisidx = BZ_Realloc(cl_strisidx, sizeof(*cl_strisidx)*cl_maxstrisidx);
	}
	return t;
}
//gl_flares.c's: a disc of light around a projectile, its middle nearer
#define EWHALOSIDES 16
static float EWPart_Halo(const model_t *mod, vec3_t rgb)
{
	const char *n = mod->name;
	if (strncmp(n, "progs/", 6))
		return 0;
	n += 6;
	if (!strcmp(n, "missile.mdl"))
	{
		VectorSet(rgb, 0.7, 0.49, 0.28);
		return 6;
	}
	if (!strcmp(n, "plasma.mdl"))
	{
		VectorSet(rgb, 0, 0.7, 0);
		return 6;
	}
	if (!strcmp(n, "bolt.mdl") || !strcmp(n, "laser.mdl"))
	{
		VectorSet(rgb, 0.2, 0.06, 0.06);
		return 24;
	}
	if (!strcmp(n, "bolt2.mdl") || !strcmp(n, "bolt3.mdl"))
	{
		VectorSet(rgb, 0.06, 0.06, 0.2);
		return 24;
	}
	return 0;
}
static void EWPart_DrawHalos(void)
{
	scenetris_t *t = NULL;
	const entity_t *e;
	vec3_t rgb, dir;
	float radius, *v;
	int i, j, first;
	if (!ew_glows || !ew_glows->ival)
		return;
	for (i = 0; i < cl_numvisedicts; i++)
	{
		e = &cl_visedicts[i];
		if (!e->model || e->model->loadstate != MLS_LOADED || e->model->type != mod_alias || (e->flags & RF_WEAPONMODEL))
			continue;
		radius = EWPart_Halo(e->model, rgb);
		if (!radius)
			continue;
		VectorSubtract(e->origin, r_origin, dir);
		if (DotProduct(dir, dir) <= radius*radius)
			continue;
		if (!t || t->numvert > 8192)
			t = EWPart_Batch(ewhaloshader, 0, 0);
		if (cl_numstrisvert+EWHALOSIDES+1 > cl_maxstrisvert)
			cl_stris_ExpandVerts(cl_numstrisvert+1024);
		if (cl_numstrisidx+EWHALOSIDES*3 > cl_maxstrisidx)
		{
			cl_maxstrisidx = cl_numstrisidx+1024*3;
			cl_strisidx = BZ_Realloc(cl_strisidx, sizeof(*cl_strisidx)*cl_maxstrisidx);
		}
		first = cl_numstrisvert - t->firstvert;
		for (j = 0; j <= EWHALOSIDES; j++)
		{	//the middle's first
			v = cl_strisvertv[cl_numstrisvert];
			if (!j)
			{
				VectorMA(e->origin, -radius, vpn, v);
				Vector4Set(cl_strisvertc[cl_numstrisvert], SRGBf(rgb[0]), SRGBf(rgb[1]), SRGBf(rgb[2]), 1);
			}
			else
			{
				float a = j*(2*M_PI/EWHALOSIDES);
				VectorMA(e->origin, radius*cos(a), vright, v);
				VectorMA(v, radius*sin(a), vup, v);
				Vector4Set(cl_strisvertc[cl_numstrisvert], 0, 0, 0, 1);
				cl_strisidx[cl_numstrisidx++] = first;
				cl_strisidx[cl_numstrisidx++] = first + j;
				cl_strisidx[cl_numstrisidx++] = first + 1 + (j%EWHALOSIDES);
				t->numidx += 3;
			}
			Vector2Set(cl_strisvertt[cl_numstrisvert], 0, 0);
			cl_numstrisvert++;
			t->numvert++;
		}
	}
}
static void PEW_DrawParticles(void)
{
	static const struct {float s, t;} corner[4] = {{0.5, 0}, {0.5, 0.5}, {0, 0.5}, {0, 0}};
	scenetris_t *t;
	ewparticle_t *p;
	vec3_t offs[4];
	float frametime = cl.time - ewoldtime;
	int i, count, first;

	if (!r_secondaryview && !r_refdef.recurse)
	{
		ewoldtime = cl.time;
		if (!cl.paused && frametime > 0 && ewactive)
			EWPart_Move(min(frametime, 1));
	}
	EWPart_DrawHalos();
	if (!ewactive)
		return;

	for (count = 0, p = ewactive; p; p = p->next)
		count++;
	t = EWPart_Batch(ewshader, count*4, count*6);
	for (i = 0; i < 3; i++)
	{
		offs[0][i] = (vup[i] + vright[i])*0.75;
		offs[1][i] = (vright[i] - vup[i])*0.75;
		offs[2][i] = -offs[0][i];
		offs[3][i] = -offs[1][i];
	}
	for (p = ewactive; p; p = p->next)
	{
		const float s = (p->picture & 1)*0.5, tt = (p->picture >> 1)*0.5;
		first = cl_numstrisvert - t->firstvert;
		for (i = 0; i < 4; i++)
		{
			VectorMA(p->org, p->scale, offs[i], cl_strisvertv[cl_numstrisvert]);
			Vector2Set(cl_strisvertt[cl_numstrisvert], s + corner[i].s, tt + corner[i].t);
			Vector4Set(cl_strisvertc[cl_numstrisvert], p->rgb[0], p->rgb[1], p->rgb[2], min(p->alpha, 255)/255);
			cl_numstrisvert++;
		}
		cl_strisidx[cl_numstrisidx++] = first + 0;
		cl_strisidx[cl_numstrisidx++] = first + 1;
		cl_strisidx[cl_numstrisidx++] = first + 2;
		cl_strisidx[cl_numstrisidx++] = first + 0;
		cl_strisidx[cl_numstrisidx++] = first + 2;
		cl_strisidx[cl_numstrisidx++] = first + 3;
	}
	t->numvert = count*4;
	t->numidx = count*6;
}

particleengine_t pe_eternalwar =
{
	"EternalWar",
	NULL,

	PEW_FindParticleType,
	PEW_Query,

	PEW_RunParticleEffectTypeString,
	PEW_ParticleTrail,
	PEW_RunParticleEffectState,
	PEW_RunParticleWeather,
	PEW_RunParticleCube,
	PEW_RunParticleEffect,
	PEW_RunParticleEffect2,
	PEW_RunParticleEffect3,
	PEW_RunParticleEffect4,
	PEW_RunParticleEffectPalette,

	PEW_ParticleTrailIndex,
	PEW_InitParticles,
	PEW_ShutdownParticles,
	PEW_DelinkTrailstate,
	PEW_ClearParticles,
	PEW_DrawParticles
};

/*
the lights: on walls and models alike, a colour of 1, 0.5, 0.25 where none's said
*/
static dlight_t *EW_Light(int key, const vec3_t org, float radius, float time, float r, float g, float b)
{
	dlight_t *dl = CL_NewDlight(key, org, radius, time, r, g, b);
	dl->flags &= ~LFLAG_FLASHBLEND;
	dl->corona = 0;
	return dl;
}
//what EF_ bits and a model's trail light up
void CLEW_EntityLights(int key, unsigned int effects, unsigned int modelflags, const vec3_t origin)
{
	vec3_t org;
	VectorCopy(origin, org);
	if (effects & EF_BRIGHTLIGHT)
	{
		org[2] += 16;
		EW_Light(key, org, 250, 0.001, 1, 1, 1);
		org[2] -= 16;
	}
	if (effects & EF_DIMLIGHT)
		EW_Light(key, org, 150 + (rand()&31), 0.001, 1, 1, 1);
	if (modelflags & MF_ROCKET)
		EW_Light(key, org, 150, 0.01, 1, 0.5, 0.25);
	else if (modelflags & (MF_GRENADE|MF_GIB|MF_ZOMGIB))
		;
	else if (modelflags & MF_TRACER)
		EW_Light(key, org, 150, 0.01, 0.42, 0.42, 0.06);
	else if (modelflags & MF_TRACER2)
		EW_Light(key, org, 150, 0.01, 0.88, 0.58, 0.31);
	else if (modelflags & MF_TRACER3)
		EW_Light(key, org, 150, 0.01, 0.73, 0.45, 0.62);
}
void CLEW_MuzzleLight(int key, const vec3_t origin, const vec3_t angles)
{
	vec3_t org, fwd;
	AngleVectors(angles, fwd, NULL, NULL);
	VectorMA(origin, 18, fwd, org);
	org[2] += 16;
	EW_Light(key, org, 150, 0.1, 1, 0.5, 0.25)->minlight = 32;
}
void CLEW_ExplosionLight(const vec3_t org, float radius, float decay, float r, float g, float b)
{
	EW_Light(0, org, radius, 0.5, r, g, b)->decay = decay;
}
#endif
