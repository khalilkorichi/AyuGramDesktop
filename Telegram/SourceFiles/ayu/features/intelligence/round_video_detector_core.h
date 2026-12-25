// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Ayu::Intelligence {

enum class RoundVideoPlatform {
	Unknown,
	iOS,
	Android,
	PC,
	Web,
};

struct RoundVideoDetection {
	RoundVideoPlatform platform = RoundVideoPlatform::Unknown;
	std::string badgeText;   // "iOS", "Android", "PC", "Web", or "" when Unknown
	std::string detailLabel; // Human-readable platform description
	std::string ftypBrand;   // Optional MP4 major brand (4 chars)
	std::string reason;      // Heuristic justification
	bool confident = false;
};

namespace detail {

[[nodiscard]] inline std::string LowerTrimmed(std::string s) {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
	for (auto &c : s) {
		if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	}
	return s;
}

[[nodiscard]] inline bool ContainsBytes(std::string_view hay, std::string_view needle) {
	return hay.find(needle) != std::string_view::npos;
}

} // namespace detail

// Pure O(1) heuristic analyzer for Round Videos (Video Notes).
// Adheres strictly to Rule 3: returns Unknown (hides badge) when uncertain
// rather than fabricating guesses.
class RoundVideoClientAnalyzer final {
public:
	// Tier 1: Fast zero-I/O metadata heuristic for inline message badge.
	[[nodiscard]] static RoundVideoDetection DetectFastFromMetadata(
			const std::string &filename,
			const std::string &mimeType,
			int width = 0,
			int height = 0) {
		const auto fn = detail::LowerTrimmed(filename);
		const auto mime = detail::LowerTrimmed(mimeType);

		if (fn == "video.mp4") {
			return RoundVideoDetection{
				.platform = RoundVideoPlatform::iOS,
				.badgeText = "iOS",
				.detailLabel = "Telegram iOS (iPhone / iPad)",
				.reason = "filename=video.mp4",
				.confident = true,
			};
		}
		if (fn.rfind("round_", 0) == 0
			|| fn.find("desktop") != std::string::npos
			|| fn.rfind("round", 0) == 0) {
			return RoundVideoDetection{
				.platform = RoundVideoPlatform::PC,
				.badgeText = "PC",
				.detailLabel = "Telegram Desktop (Windows / macOS / Linux)",
				.reason = "filename=" + fn,
				.confident = true,
			};
		}
		if (fn.find("web") != std::string::npos || mime == "video/webm") {
			return RoundVideoDetection{
				.platform = RoundVideoPlatform::Web,
				.badgeText = "Web",
				.detailLabel = "Telegram Web",
				.reason = (mime == "video/webm") ? "mime=video/webm" : ("filename=" + fn),
				.confident = true,
			};
		}
		if (fn.empty() && (mime.empty() || mime == "video/mp4")) {
			// Official Telegram Android omits DocumentAttributeFilename on standard square round videos.
			// Require exact standard round dimensions (240/384/400/480/640) to avoid false positives on bots/re-encodes.
			const auto isStandardRound = (width == height)
				&& (width == 240 || width == 384 || width == 400 || width == 480 || width == 640);
			if (isStandardRound) {
				return RoundVideoDetection{
					.platform = RoundVideoPlatform::Android,
					.badgeText = "Android",
					.detailLabel = "Telegram Android",
					.reason = "no_filename_standard_dims",
					.confident = true,
				};
			}
		}

		// Uncertain / third-party custom filename — do NOT fabricate a guess.
		return RoundVideoDetection{
			.platform = RoundVideoPlatform::Unknown,
			.badgeText = {},
			.detailLabel = "Unknown / Custom Client",
			.reason = fn.empty() ? "insufficient_metadata" : ("custom_filename=" + fn),
			.confident = false,
		};
	}

	// Tier 2: Deep MP4 header + tail (moov/udta/meta) inspection + filename cross-check.
	[[nodiscard]] static RoundVideoDetection DetectDeepFromMp4Header(
			const std::string &filename,
			const std::string &mimeType,
			std::string_view headerBytes,
			std::string_view tailBytes = {},
			int width = 0,
			int height = 0) {
		auto base = DetectFastFromMetadata(filename, mimeType, width, height);
		if (headerBytes.size() >= 12 && headerBytes.substr(4, 4) == "ftyp") {
			base.ftypBrand = std::string(headerBytes.substr(8, 4));
		}
		const auto hasAtom = [&](std::string_view needle) {
			return detail::ContainsBytes(headerBytes, needle)
				|| (!tailBytes.empty() && detail::ContainsBytes(tailBytes, needle));
		};

		// Apple / Core Media markers (highest confidence for iOS, overrides generic names).
		if (hasAtom("Core Media")
			|| hasAtom("com.apple")
			|| hasAtom("Apple")
			|| base.ftypBrand == "qt  "
			|| base.ftypBrand == "CAEP") {
			base.platform = RoundVideoPlatform::iOS;
			base.badgeText = "iOS";
			base.detailLabel = "Telegram iOS (Core Media / Apple)";
			base.reason = "mp4_apple_signature";
			base.confident = true;
			return base;
		}

		// Android Stagefright / MediaCodec markers.
		if (hasAtom("libstagefright")
			|| hasAtom("c2.android")
			|| hasAtom("OMX.google")
			|| hasAtom("Android")) {
			base.platform = RoundVideoPlatform::Android;
			base.badgeText = "Android";
			base.detailLabel = "Telegram Android (MediaCodec)";
			base.reason = "mp4_android_signature";
			base.confident = true;
			return base;
		}

		// FFmpeg / libavformat markers (Telegram Desktop).
		if (hasAtom("Lavf")
			|| hasAtom("Lavc")) {
			base.platform = RoundVideoPlatform::PC;
			base.badgeText = "PC";
			base.detailLabel = "Telegram Desktop (FFmpeg / Lavf)";
			base.reason = "mp4_lavf_signature";
			base.confident = true;
			return base;
		}

		return base;
	}
};

// Bounded thread-safe LRU cache (max 1000 entries) keyed by (accountId, peerId, msgId, editDate).
class RoundVideoLruCache final {
public:
	struct Key {
		uint64_t accountId = 0;
		uint64_t peerId = 0;
		int64_t msgId = 0;
		int64_t editDate = 0;

		bool operator==(const Key &o) const {
			return accountId == o.accountId
				&& peerId == o.peerId
				&& msgId == o.msgId
				&& editDate == o.editDate;
		}
	};

	struct KeyHash {
		std::size_t operator()(const Key &k) const noexcept {
			auto h = std::hash<uint64_t>{}(k.accountId);
			h ^= std::hash<uint64_t>{}(k.peerId) + 0x9e3779b9 + (h << 6) + (h >> 2);
			h ^= std::hash<int64_t>{}(k.msgId) + 0x9e3779b9 + (h << 6) + (h >> 2);
			h ^= std::hash<int64_t>{}(k.editDate) + 0x9e3779b9 + (h << 6) + (h >> 2);
			return h;
		}
	};

	explicit RoundVideoLruCache(std::size_t capacity = 1000)
	: _capacity(std::max<std::size_t>(16, capacity)) {
	}

	[[nodiscard]] std::optional<RoundVideoDetection> get(const Key &key) {
		std::lock_guard lock(_mutex);
		const auto it = _map.find(key);
		if (it == _map.end()) {
			return std::nullopt;
		}
		_lru.splice(_lru.begin(), _lru, it->second);
		return it->second->second;
	}

	void put(const Key &key, const RoundVideoDetection &value) {
		std::lock_guard lock(_mutex);
		const auto it = _map.find(key);
		if (it != _map.end()) {
			it->second->second = value;
			_lru.splice(_lru.begin(), _lru, it->second);
			return;
		}
		if (_lru.size() >= _capacity) {
			const auto &oldKey = _lru.back().first;
			_map.erase(oldKey);
			_lru.pop_back();
		}
		_lru.emplace_front(key, value);
		_map[key] = _lru.begin();
	}

	void clearAccount(uint64_t accountId) {
		std::lock_guard lock(_mutex);
		for (auto it = _lru.begin(); it != _lru.end();) {
			if (it->first.accountId == accountId) {
				_map.erase(it->first);
				it = _lru.erase(it);
			} else {
				++it;
			}
		}
	}

	[[nodiscard]] std::size_t size() const {
		std::lock_guard lock(_mutex);
		return _lru.size();
	}

private:
	using List = std::list<std::pair<Key, RoundVideoDetection>>;
	std::size_t _capacity;
	mutable std::mutex _mutex;
	List _lru;
	std::unordered_map<Key, List::iterator, KeyHash> _map;
};

} // namespace Ayu::Intelligence
