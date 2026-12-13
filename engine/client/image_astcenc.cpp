// ASTC textures of the OpenGL ES 3.2 renderer (image_astcenc.h). Called from FTE's loader threads, several
// at once: no state here but the cache switch (atomic), the kept-uncompressed set and the stats (locked / atomic).
#ifdef FTE_ASTC

#include "image_astcenc.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

#include <android/log.h>

#include "AstcTextures.h"
#include "astc_texture_cache.h"

namespace {

// Bump when what a texture becomes changes in a way the encoder's revision does not tell: the footprints chosen, the
// alpha check, the levels kept. Part of every texture's hash.
const uint32_t FTE_ASTC_VERSION = 1;

// The disk cache's limit: the game's textures, and replacement packs' at several times their size
const uint64_t DISK_CACHE_BYTES = 1024ULL * 1024 * 1024;

const unsigned int MAX_LEVELS = 72;

// The launcher's setTextureCacheData (JNA, the java side's thread): the cache is started at its first use
std::atomic<bool> s_cacheEnabled{false};
std::mutex s_cacheDirMutex;
std::string s_cacheDir;

// A texture whose alpha did not survive is recorded in the disk cache too, as a 1 byte entry of format 0 under its hash
// mixed with this (an entry of its own: TryGetCached removes an entry of another format), so that no later start
// compresses it again
const uint64_t KEPT_KEY = 0x9e3779b97f4a7c15ULL;
const uint8_t KEPT_MARK = 1;

// the hashes of the textures whose alpha did not survive in this run: not compressed again
std::mutex s_keptMutex;
std::unordered_set<uint64_t> s_kept;

std::atomic<unsigned> s_fromCache{0}, s_compressed{0}, s_uncompressed{0};

bool CacheOn() {
	if (!s_cacheEnabled.load(std::memory_order_acquire)) {
		return false;
	}
	static std::once_flag started;
	std::call_once(started, []() {
		std::string dir;
		{
			std::lock_guard<std::mutex> lock(s_cacheDirMutex);
			dir = s_cacheDir;
		}
		AstcTextureCache::Instance().Init(dir.c_str(), DISK_CACHE_BYTES);
	});
	return AstcTextureCache::Instance().Initialized();
}

uint64_t FnvMix(uint64_t hash, const void *data, size_t size) {
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	for (size_t i = 0; i < size; i++) {
		hash ^= bytes[i];
		hash *= 1099511628211ULL;
	}
	return hash;
}

// The blocks of every level from 'all' (one after the other) into malloc'd buffers
bool Split(const std::vector<uint8_t> &all, unsigned int count, const size_t *levelSizes, void **blocks, size_t *sizes) {
	size_t offset = 0;
	for (unsigned int i = 0; i < count; i++) {
		blocks[i] = std::malloc(levelSizes[i] ? levelSizes[i] : 1);
		if (!blocks[i]) {
			for (unsigned int j = 0; j < i; j++) {
				std::free(blocks[j]);
				blocks[j] = nullptr;
			}
			return false;
		}
		std::memcpy(blocks[i], all.data() + offset, levelSizes[i]);
		sizes[i] = levelSizes[i];
		offset += levelSizes[i];
	}
	return true;
}

}  // namespace

extern "C" {

// JNA (the launcher's thread): the cache on or off, and its folder (a null or empty folder: off)
__attribute__((used)) __attribute__((visibility("default")))
void setTextureCacheData(const int enableTextureCache, const char *pathToTextureCacheDir) {
	{
		std::lock_guard<std::mutex> lock(s_cacheDirMutex);
		s_cacheDir = pathToTextureCacheDir != nullptr ? pathToTextureCacheDir : "";
	}
	s_cacheEnabled.store(enableTextureCache != 0, std::memory_order_release);
}

const char *FTEASTC_Describe(void) {
	return astctex::Describe();
}

void FTEASTC_Footprint(int kind, int transparent, int *blockwidth, int *blockheight) {
	const astctex::Footprint footprint =
		kind == FTEASTC_DETAIL || transparent ? astctex::DetailFootprint() : astctex::WorldFootprint();
	*blockwidth = footprint.x;
	*blockheight = footprint.y;
}

int FTEASTC_Compress(const fteastc_level_t *levels, unsigned int count, int bgra, int srgb, int opaque, int transparent,
	int blockwidth, int blockheight, void **blocks, size_t *sizes) {
	if (!levels || !count || count > MAX_LEVELS || !blocks || !sizes ||
		!astctex::IsFootprint(blockwidth, blockheight)) {
		return 0;
	}
	static std::once_flag logged;
	std::call_once(logged, []() {
		__android_log_print(ANDROID_LOG_INFO, "FTEQW", "ASTC textures: %s; textures with transparency 4x4, alpha error "
			"at most %d (mip levels %d), alpha 0 decodes below %d", astctex::Describe(), FTEASTC_MAX_ALPHA_ERROR,
			FTEASTC_MIP_ALPHA_ERROR, FTEASTC_ALPHA_FLOOR);
	});
	const astctex::Footprint footprint{blockwidth, blockheight};
	const uint32_t glFormat = astctex::GLFormat(footprint, srgb != 0);
	const astctex::Order order = bgra ? astctex::Order::BGRA : astctex::Order::RGBA;
	size_t levelSizes[MAX_LEVELS];
	size_t total = 0;
	uint64_t hash = 14695981039346656037ULL;
	for (unsigned int i = 0; i < count; i++) {
		if (!levels[i].data || !levels[i].width || !levels[i].height) {
			return 0;
		}
		levelSizes[i] = astctex::LevelSize((int)levels[i].width, (int)levels[i].height, footprint);
		total += levelSizes[i];
		hash = FnvMix(hash, levels[i].data, (size_t)levels[i].width * levels[i].height * 4);
		const uint32_t dims[] = {levels[i].width, levels[i].height};
		hash = FnvMix(hash, dims, sizeof(dims));
	}
	const uint32_t parts[] = {FTE_ASTC_VERSION, astctex::EncoderRevision(), glFormat, count, (uint32_t)bgra,
		(uint32_t)opaque, (uint32_t)transparent};
	hash = FnvMix(hash, parts, sizeof(parts));
	{
		std::lock_guard<std::mutex> lock(s_keptMutex);
		if (s_kept.count(hash)) {
			return 0;
		}
	}

	std::vector<uint8_t> all;
	const bool cached = CacheOn();
	if (cached) {
		AstcTextureCache &cache = AstcTextureCache::Instance();
		size_t got = 0;
		const int w = (int)levels[0].width, h = (int)levels[0].height;
		bool found = cache.TryGetFromRamCache(hash, all, &got) && got == total;
		if (!found && cache.TryGetCached(hash, w, h, (int)glFormat, (int)count, all, &got) && got == total) {
			cache.SaveToRamCache(hash, all.data(), total, w, h, glFormat);
			found = true;
		}
		if (found) {
			if (!Split(all, count, levelSizes, blocks, sizes)) {
				return 0;
			}
			s_fromCache++;
			return 1;
		}
		if (cache.TryGetCached(hash ^ KEPT_KEY, w, h, 0, (int)count, all, &got) && got == 1) {
			// (kept uncompressed by an earlier start)
			std::lock_guard<std::mutex> lock(s_keptMutex);
			s_kept.insert(hash);
			s_uncompressed++;
			return 0;
		}
	}

	all.resize(total);
	size_t offset = 0;
	for (unsigned int i = 0; i < count; i++) {
		bool ok;
		if (transparent) {
			ok = astctex::EncodeCheckedAlpha((const uint8_t *)levels[i].data, (int)levels[i].width, (int)levels[i].height,
				0, order, footprint, i == 0 ? FTEASTC_MAX_ALPHA_ERROR : FTEASTC_MIP_ALPHA_ERROR, all.data() + offset,
				nullptr, nullptr, FTEASTC_ALPHA_FLOOR);
		} else {
			ok = astctex::Encode((const uint8_t *)levels[i].data, (int)levels[i].width, (int)levels[i].height, 0, order,
				footprint, srgb ? astctex::Content::ColorSRGB : astctex::Content::Color, true, all.data() + offset);
		}
		if (!ok) {
			// its transparency would not survive (or an error): uncompressed, and not tried again in this run nor
			// (recorded) in the next ones
			if (cached) {
				AstcTextureCache::Instance().SaveToCacheAsync(hash ^ KEPT_KEY, (int)levels[0].width,
					(int)levels[0].height, 0, (int)count, &KEPT_MARK, 1);
			}
			std::lock_guard<std::mutex> lock(s_keptMutex);
			s_kept.insert(hash);
			s_uncompressed++;
			return 0;
		}
		offset += levelSizes[i];
	}
	if (cached) {
		const int w = (int)levels[0].width, h = (int)levels[0].height;
		AstcTextureCache::Instance().SaveToRamCache(hash, all.data(), total, w, h, glFormat);
		AstcTextureCache::Instance().SaveToCacheAsync(hash, w, h, (int)glFormat, (int)count, all.data(), total);
	}
	if (!Split(all, count, levelSizes, blocks, sizes)) {
		return 0;
	}
	s_compressed++;
	return 1;
}

void FTEASTC_Stats(char *out, size_t outsize) {
	const astctex::Stats encoder = astctex::TakeStats();
	std::snprintf(out, outsize, "ASTC textures: %u from the cache, %u compressed, %u kept uncompressed; the encoder "
		"since the last report: %u images, %.2f Mtexels, %.0f ms\n", s_fromCache.load(), s_compressed.load(),
		s_uncompressed.load(), encoder.images, encoder.texels / 1e6, encoder.ms);
}

}  // extern "C"

#endif  // FTE_ASTC
