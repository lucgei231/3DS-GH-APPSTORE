#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <png.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <sys/stat.h>

namespace {

const char *kPagesRoot = "https://lucgei231.github.io/3DS-GH-APPSTORE/";
const char *kAppRoot = "sdmc:/3ds/GH-App-Store";
const size_t kCatalogLimit = 2 * 1024 * 1024;
const u32 kAvatarSize = 64;
const u32 kTransferChunk = 0x1000;
const u32 kSocBufferSize = 0x100000;

struct Json {
	enum Type { Null, Boolean, Number, String, Array, Object } type;
	std::string text;
	std::vector<Json> items;
	std::vector<std::pair<std::string, Json> > fields;

	Json() : type(Null) {}

	const Json *get(const char *key) const {
		for (size_t i = 0; i < fields.size(); ++i)
			if (fields[i].first == key) return &fields[i].second;
		return NULL;
	}

	const Json *at(size_t index) const {
		return index < items.size() ? &items[index] : NULL;
	}

	std::string stringValue(const char *fallback = "") const {
		return type == String || type == Number ? text : fallback;
	}

	unsigned long numberValue(unsigned long fallback = 0) const {
		return type == Number ? strtoul(text.c_str(), NULL, 10) : fallback;
	}
};

class JsonParser {
public:
	explicit JsonParser(const std::string &input) : input_(input), pos_(0), valid_(true) {}

	bool parse(Json &out) {
		skipSpace();
		if (!parseValue(out, 0)) return false;
		skipSpace();
		return valid_ && pos_ == input_.size();
	}

private:
	const std::string &input_;
	size_t pos_;
	bool valid_;

	void skipSpace() {
		while (pos_ < input_.size() && (input_[pos_] == ' ' || input_[pos_] == '\n' ||
		       input_[pos_] == '\r' || input_[pos_] == '\t')) ++pos_;
	}

	static void appendUtf8(std::string &out, unsigned int code) {
		if (code < 0x80) out += static_cast<char>(code);
		else if (code < 0x800) {
			out += static_cast<char>(0xc0 | (code >> 6));
			out += static_cast<char>(0x80 | (code & 0x3f));
		} else {
			out += static_cast<char>(0xe0 | (code >> 12));
			out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
			out += static_cast<char>(0x80 | (code & 0x3f));
		}
	}

	bool parseString(std::string &out) {
		if (pos_ >= input_.size() || input_[pos_++] != '"') return false;
		while (pos_ < input_.size()) {
			const unsigned char c = static_cast<unsigned char>(input_[pos_++]);
			if (c == '"') return true;
			if (c < 0x20) return false;
			if (c != '\\') {
				out += static_cast<char>(c);
				continue;
			}
			if (pos_ >= input_.size()) return false;
			const char escaped = input_[pos_++];
			switch (escaped) {
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u': {
					if (pos_ + 4 > input_.size()) return false;
					unsigned int code = 0;
					for (int i = 0; i < 4; ++i) {
						const char h = input_[pos_++];
						code <<= 4;
						if (h >= '0' && h <= '9') code |= h - '0';
						else if (h >= 'a' && h <= 'f') code |= h - 'a' + 10;
						else if (h >= 'A' && h <= 'F') code |= h - 'A' + 10;
						else return false;
					}
					appendUtf8(out, code);
					break;
				}
				default: return false;
			}
		}
		return false;
	}

	bool parseValue(Json &out, unsigned int depth) {
		if (depth > 64 || pos_ >= input_.size()) return false;
		skipSpace();
		if (pos_ >= input_.size()) return false;
		if (input_[pos_] == '"') {
			out.type = Json::String;
			return parseString(out.text);
		}
		if (input_[pos_] == '{') {
			out.type = Json::Object;
			++pos_;
			skipSpace();
			if (pos_ < input_.size() && input_[pos_] == '}') { ++pos_; return true; }
			while (valid_) {
				skipSpace();
				std::string key;
				if (!parseString(key)) return false;
				skipSpace();
				if (pos_ >= input_.size() || input_[pos_++] != ':') return false;
				Json value;
				if (!parseValue(value, depth + 1)) return false;
				out.fields.push_back(std::make_pair(key, value));
				skipSpace();
				if (pos_ >= input_.size()) return false;
				if (input_[pos_] == '}') { ++pos_; return true; }
				if (input_[pos_++] != ',') return false;
			}
			return false;
		}
		if (input_[pos_] == '[') {
			out.type = Json::Array;
			++pos_;
			skipSpace();
			if (pos_ < input_.size() && input_[pos_] == ']') { ++pos_; return true; }
			while (valid_) {
				Json value;
				if (!parseValue(value, depth + 1)) return false;
				out.items.push_back(value);
				skipSpace();
				if (pos_ >= input_.size()) return false;
				if (input_[pos_] == ']') { ++pos_; return true; }
				if (input_[pos_++] != ',') return false;
			}
			return false;
		}
		if (input_.compare(pos_, 4, "true") == 0) {
			out.type = Json::Boolean; out.text = "true"; pos_ += 4; return true;
		}
		if (input_.compare(pos_, 5, "false") == 0) {
			out.type = Json::Boolean; out.text = "false"; pos_ += 5; return true;
		}
		if (input_.compare(pos_, 4, "null") == 0) {
			out.type = Json::Null; pos_ += 4; return true;
		}
		const size_t start = pos_;
		if (input_[pos_] == '-') ++pos_;
		while (pos_ < input_.size() && (isdigit(static_cast<unsigned char>(input_[pos_])) ||
		       input_[pos_] == '.' || input_[pos_] == 'e' || input_[pos_] == 'E' ||
		       input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
		if (pos_ == start) return false;
		out.type = Json::Number;
		out.text = input_.substr(start, pos_ - start);
		return true;
	}
};

struct Asset {
	std::string name;
	std::string format;
	std::string url;
	unsigned long size;

	Asset() : size(0) {}
};

struct App {
	std::string slug;
	std::string name;
	std::string owner;
	std::string avatar;
	std::string description;
	std::string repository;
	unsigned long stars;
	std::vector<Asset> assets;
	C3D_Tex avatarTexture;
	Tex3DS_SubTexture avatarSubTexture;
	bool avatarLoaded;

	App() : stars(0), avatarLoaded(false) {
		memset(&avatarTexture, 0, sizeof(avatarTexture));
		memset(&avatarSubTexture, 0, sizeof(avatarSubTexture));
	}
};

enum Tab { Browse = 0, Details = 1, Downloads = 2, Settings = 3 };

std::vector<App> apps;
std::vector<size_t> visibleApps;
std::vector<std::string> downloadLog;
C3D_RenderTarget *topTarget;
C3D_RenderTarget *bottomTarget;
C2D_TextBuf textBuffer;
Tab activeTab = Browse;
size_t selectedApp = 0;
size_t selectedAsset = 0;
size_t avatarPageStart = static_cast<size_t>(-1);
std::string searchQuery;
std::string statusMessage = "Press X to refresh the catalog.";
float downloadProgress = 0.0f;
bool catalogLoading = false;
bool networkReady = false;
bool new3dsWorkersReady = false;
bool searchRequested = false;
bool frameDirty = true;
u64 lastFrameTime = 0;
struct DownloadRequest {
	std::string url;
	std::string path;
	std::string *memory;
	bool backgroundCache;
	bool done;
	bool success;
	bool cancelRequested;
	float progress;

	DownloadRequest()
		: memory(NULL), backgroundCache(false), done(false), success(false),
		  cancelRequested(false), progress(0.0f) {}
};
LightLock downloadLock;
std::vector<DownloadRequest *> downloadQueue;
Thread downloadWorkerThread = NULL;
bool downloadWorkerStop = false;
bool workersStopping = false;
DownloadRequest *activeDownloadRequest = NULL;
DownloadRequest appDownloadRequest;
bool appDownloadInProgress = false;
DownloadRequest catalogRequest;
std::string catalogBody;
App appDownloadApp;
std::vector<Asset> appDownloadAssets;
size_t appDownloadNextAsset = 0;
std::string appDownloadTarget;

struct AvatarCacheProgress {
	bool running;
	bool downloading;
	size_t checked;
	size_t total;
	size_t failed;
	float transfer;

	AvatarCacheProgress()
		: running(false), downloading(false), checked(0), total(0), failed(0),
		  transfer(0.0f) {}
};
AvatarCacheProgress avatarCacheProgress;
LightLock avatarCacheLock;
Thread avatarCacheThread = NULL;
bool avatarCacheFinalizePending = false;
std::vector<size_t> avatarCacheApps;
std::string catalogCacheCandidate;
struct PendingAvatarTexture {
	size_t appIndex;
	std::string texturePath;
	std::string pngPath;
	std::string legacyPath;
	std::vector<u8> pixels;
	bool loaded;

	PendingAvatarTexture()
		: appIndex(0), loaded(false) {}
};
std::vector<PendingAvatarTexture> pendingAvatarTextures;
Thread avatarPageThread = NULL;
bool avatarPageLoadCompleted = false;
bool avatarPageLoadPending = false;
size_t avatarPageRequestedStart = static_cast<size_t>(-1);
size_t avatarPageLoadGeneration = 0;
size_t appListGeneration = 0;

AvatarCacheProgress readAvatarCacheProgress() {
	LightLock_Lock(&avatarCacheLock);
	const AvatarCacheProgress progress = avatarCacheProgress;
	LightLock_Unlock(&avatarCacheLock);
	return progress;
}

void updateAvatarCacheProgress(bool downloading, float transfer,
                               size_t checked, size_t failed) {
	LightLock_Lock(&avatarCacheLock);
	avatarCacheProgress.downloading = downloading;
	avatarCacheProgress.transfer = transfer;
	avatarCacheProgress.checked = checked;
	avatarCacheProgress.failed = failed;
	LightLock_Unlock(&avatarCacheLock);
}

bool darkTheme = false;
u32 kBackground = C2D_Color32(241, 245, 249, 255);
u32 kPanel = C2D_Color32(255, 255, 255, 255);
u32 kPanelLight = C2D_Color32(220, 232, 243, 255);
u32 kAccent = C2D_Color32(22, 126, 91, 255);
u32 kGold = C2D_Color32(139, 83, 0, 255);
u32 kText = C2D_Color32(25, 39, 54, 255);
u32 kMuted = C2D_Color32(83, 101, 120, 255);
u32 kTrack = C2D_Color32(202, 213, 224, 255);
u32 kAvatarText = C2D_Color32(255, 255, 255, 255);

void applyTheme() {
	if (darkTheme) {
		kBackground = C2D_Color32(25, 29, 36, 255);
		kPanel = C2D_Color32(39, 45, 54, 255);
		kPanelLight = C2D_Color32(57, 68, 80, 255);
		kAccent = C2D_Color32(68, 190, 145, 255);
		kGold = C2D_Color32(240, 190, 93, 255);
		kText = C2D_Color32(255, 255, 255, 255);
		kMuted = C2D_Color32(167, 180, 193, 255);
		kTrack = C2D_Color32(68, 78, 89, 255);
	} else {
		kBackground = C2D_Color32(241, 245, 249, 255);
		kPanel = C2D_Color32(255, 255, 255, 255);
		kPanelLight = C2D_Color32(220, 232, 243, 255);
		kAccent = C2D_Color32(22, 126, 91, 255);
		kGold = C2D_Color32(139, 83, 0, 255);
		kText = C2D_Color32(0, 0, 0, 255);
		kMuted = C2D_Color32(83, 101, 120, 255);
		kTrack = C2D_Color32(202, 213, 224, 255);
	}
}

void loadSettings() {
	FILE *file = fopen("sdmc:/3ds/GH-App-Store/settings.cfg", "rb");
	if (!file) return;
	char value[32] = {};
	if (fgets(value, sizeof(value), file)) darkTheme = strncmp(value, "theme=dark", 10) == 0;
	fclose(file);
	applyTheme();
}

bool saveSettings() {
	FILE *file = fopen("sdmc:/3ds/GH-App-Store/settings.cfg", "wb");
	if (!file) return false;
	const char *value = darkTheme ? "theme=dark\n" : "theme=light\n";
	const bool written = fwrite(value, 1, strlen(value), file) == strlen(value);
	const bool closed = fclose(file) == 0;
	return written && closed;
}

void render();

std::string safeComponent(const std::string &value) {
	std::string result;
	for (size_t i = 0; i < value.size(); ++i) {
		const unsigned char c = static_cast<unsigned char>(value[i]);
		if (isalnum(c) || c == '-' || c == '_' || c == '.') result += static_cast<char>(c);
	}
	return result.empty() ? "download" : result;
}

std::string readCatalogUrl() {
	FILE *file = fopen("sdmc:/3ds/GH-App-Store/catalog-url.txt", "rb");
	if (!file) return std::string(kPagesRoot) + "catalog.json";
	char buffer[512];
	const size_t count = fread(buffer, 1, sizeof(buffer) - 1, file);
	fclose(file);
	buffer[count] = '\0';
	std::string url(buffer);
	while (!url.empty() && (url[url.size() - 1] == '\r' || url[url.size() - 1] == '\n' ||
	       url[url.size() - 1] == ' ' || url[url.size() - 1] == '\t')) url.erase(url.size() - 1);
	return url.empty() ? std::string(kPagesRoot) + "catalog.json" : url;
}

bool jsonValuesEqual(const Json &left, const Json &right) {
	if (left.type != right.type || left.text != right.text ||
	    left.items.size() != right.items.size() ||
	    left.fields.size() != right.fields.size())
		return false;
	for (size_t i = 0; i < left.items.size(); ++i)
		if (!jsonValuesEqual(left.items[i], right.items[i])) return false;
	for (size_t i = 0; i < left.fields.size(); ++i) {
		const Json *match = right.get(left.fields[i].first.c_str());
		if (!match || !jsonValuesEqual(left.fields[i].second, *match)) return false;
	}
	return true;
}

bool cachedCatalogMatches(const Json &appsList) {
	FILE *file = fopen("sdmc:/3ds/GH-App-Store/catalog-cache.json", "rb");
	if (!file) return false;
	std::string cached;
	char buffer[1024];
	while (cached.size() <= kCatalogLimit) {
		const size_t count = fread(buffer, 1, sizeof(buffer), file);
		cached.append(buffer, count);
		if (count < sizeof(buffer)) break;
	}
	const bool readFailed = ferror(file) != 0;
	fclose(file);
	if (readFailed || cached.size() > kCatalogLimit) return false;
	Json root;
	JsonParser parser(cached);
	if (!parser.parse(root) || root.type != Json::Object) return false;
	const Json *oldApps = root.get("apps");
	return oldApps && jsonValuesEqual(*oldApps, appsList);
}

bool saveCatalogCache() {
	FILE *file = fopen("sdmc:/3ds/GH-App-Store/catalog-cache.json", "wb");
	if (!file) return false;
	const bool written =
		fwrite(catalogCacheCandidate.data(), 1, catalogCacheCandidate.size(), file) ==
		catalogCacheCandidate.size();
	const bool closed = fclose(file) == 0;
	return written && closed;
}

u32 avatarColor(size_t index) {
	static const u32 colors[] = {
		C2D_Color32(73, 139, 218, 255), C2D_Color32(207, 117, 128, 255),
		C2D_Color32(111, 171, 133, 255), C2D_Color32(168, 126, 203, 255),
		C2D_Color32(219, 151, 87, 255), C2D_Color32(63, 165, 170, 255)
	};
	return colors[index % (sizeof(colors) / sizeof(colors[0]))];
}

void drawText(const std::string &value, float x, float y, float scale, u32 color,
              float wrapWidth = 0.0f) {
	C2D_Text text;
	if (!C2D_TextParse(&text, textBuffer, value.c_str())) return;
	const u32 flags = wrapWidth > 0.0f
		? C2D_WithColor | C2D_WordWrap : C2D_WithColor;
	C2D_DrawText(&text, flags, x, y, 0.9f, scale, scale, color,
	             wrapWidth > 0.0f ? wrapWidth : 0.0f);
	C2D_DrawText(&text, flags, x + 0.45f, y, 0.9f, scale, scale, color,
	             wrapWidth > 0.0f ? wrapWidth : 0.0f);
}

void drawPanel(float x, float y, float width, float height, u32 color) {
	C2D_DrawRectSolid(x, y, 0.7f, width, height, color);
}

void drawPanelFront(float x, float y, float width, float height, u32 color) {
	C2D_DrawRectSolid(x, y, 0.8f, width, height, color);
}

void drawLoadingPanel(const std::string &title, const std::string &detail,
                      float progress) {
	drawPanel(18, 53, 364, 164, kPanel);
	drawText(title, 47, 79, 0.42f, kAccent);
	drawText(detail.substr(0, 42), 42, 111, 0.30f, kText);
	drawPanel(42, 145, 316, 17, kTrack);
	if (progress > 0.0f)
		drawPanelFront(42, 145, 316.0f * std::min(progress, 1.0f), 17, kAccent);
}

void drawAvatar(App &app, size_t index, float x, float y, float size) {
	if (app.avatarLoaded) {
		C2D_Image image = {&app.avatarTexture, &app.avatarSubTexture};
		const float scale = size / kAvatarSize;
		C2D_DrawImageAt(image, x, y, 0.8f, NULL, scale, scale);
		return;
	}
	C2D_DrawCircleSolid(x + size / 2, y + size / 2, 0.8f, size / 2, avatarColor(index));
	std::string initials = app.owner.empty() ? "?" : app.owner.substr(0, 1);
	drawText(initials, x + size * 0.34f, y + size * 0.27f, size * 0.018f, kAvatarText);
}

void drawTopScreen() {
	C2D_TargetClear(topTarget, kBackground);
	C2D_SceneBegin(topTarget);
	drawPanel(0, 0, 400, 7, kAccent);
	if (activeTab == Browse) {
		drawText("GH  /  APP STORE", 12, 12, 0.40f, kText);
		if (!searchQuery.empty())
			drawText(("SEARCH: " + searchQuery).substr(0, 30), 205, 15, 0.28f, kAccent);
		else
			drawText("Y  SEARCH", 320, 15, 0.28f, kMuted);
		const AvatarCacheProgress cache = readAvatarCacheProgress();
		if (cache.running) {
			float progress = cache.total
				? static_cast<float>(cache.checked) /
				  static_cast<float>(cache.total)
				: 1.0f;
			if (cache.checked < cache.total)
				progress += cache.transfer / static_cast<float>(cache.total);
			drawLoadingPanel(cache.downloading ? "DOWNLOADING APP ICONS"
			                                   : "CHECKING SAVED ICONS",
			                 std::to_string(cache.checked) + " / " +
			                 std::to_string(cache.total) + " apps",
			                 progress);
			return;
		}
		if (visibleApps.empty()) {
			if (catalogLoading) {
				LightLock_Lock(&downloadLock);
				const float progress = catalogRequest.progress;
				LightLock_Unlock(&downloadLock);
				drawLoadingPanel("FETCHING GITHUB CATALOG", statusMessage,
				                 progress);
			} else {
				drawPanel(14, 53, 372, 162, kPanel);
				drawText("NO APPS FOUND", 42, 78, 0.48f, kAccent);
				drawText(statusMessage.substr(0, 42), 42, 111, 0.32f, kText);
				drawText("Y  SEARCH    X  REFRESH", 42, 154, 0.38f, kMuted);
			}
			return;
		}

		const size_t pageStart = (selectedApp / 10) * 10;
		for (size_t cell = 0; cell < 10 && pageStart + cell < visibleApps.size(); ++cell) {
			const size_t position = pageStart + cell;
			const size_t appIndex = visibleApps[position];
			App &app = apps[appIndex];
			const size_t row = cell / 5;
			const size_t column = cell % 5;
			const float x = 4.0f + static_cast<float>(column) * 79.0f;
			const float y = 38.0f + static_cast<float>(row) * 91.0f;
			const bool selected = position == selectedApp;
			drawPanel(x, y, 75, 86, selected ? kPanelLight : kPanel);
			if (selected) drawPanel(x, y, 75, 3, kAccent);
			drawAvatar(app, appIndex, x + 14, y + 6, 48);
			drawText(app.name.substr(0, 10), x + 3, y + 58, 0.31f,
			         kText);
			drawText(app.owner.substr(0, 11), x + 3, y + 75, 0.27f, kGold);
		}
		drawText(std::to_string(pageStart + 1) + "-" +
		         std::to_string(std::min(pageStart + 10, visibleApps.size())) + " / " +
		         std::to_string(visibleApps.size()), 321, 225, 0.25f, kMuted);
	} else if (activeTab == Settings) {
		drawText("GH  /  SETTINGS", 16, 15, 0.40f, kText);
		drawPanel(14, 47, 372, 162, kPanel);
		drawText("COLOR THEME", 31, 65, 0.38f, kText);
		drawText("Choose the screen colors used by the app.", 31, 92, 0.30f, kMuted);
		drawPanel(31, 125, 160, 47, darkTheme ? kPanel : kPanelLight);
		drawPanel(199, 125, 160, 47, darkTheme ? kPanelLight : kPanel);
		drawText("LIGHT", 86, 139, 0.38f, darkTheme ? kMuted : kAccent);
		drawText("DARK", 255, 139, 0.38f, darkTheme ? kAccent : kMuted);
		drawText("A / LEFT / RIGHT  CHANGE THEME", 31, 185, 0.28f, kMuted);
		drawText("L / R  TABS", 16, 225, 0.28f, kMuted);
	} else {
		drawText(activeTab == Details ? "RELEASES  /  DOWNLOAD" : "GH  /  DOWNLOAD QUEUE",
		         16, 15, 0.40f, kText);
		if (selectedApp < visibleApps.size()) {
			const size_t appIndex = visibleApps[selectedApp];
			App &app = apps[appIndex];
			drawPanel(14, 47, 372, 162, kPanel);
			drawAvatar(app, appIndex, 31, 65, 80);
			drawText(app.name.substr(0, 25), 126, 67, 0.50f, kText);
			drawText("by " + app.owner.substr(0, 28), 128, 99, 0.35f, kAccent);
			drawText(std::to_string(app.stars) + " stars  /  " +
			         std::to_string(app.assets.size()) + " release files",
			         128, 126, 0.31f, kGold);
			drawText(app.repository.substr(0, 42), 128, 151, 0.25f, kMuted);
			drawText("B  BACK TO APPS", 128, 181, 0.29f, kAccent);
		}
		drawText("L / R  TABS", 16, 225, 0.28f, kMuted);
	}
}

void drawBottomTabs() {
	C2D_TargetClear(bottomTarget, kBackground);
	C2D_SceneBegin(bottomTarget);
	drawPanel(0, 0, 320, 240, kBackground);
	drawPanel(0, 0, 320, 43, kPanel);
	const char *labels[] = {"BROWSE", "RELEASES", "QUEUE", "SETTINGS"};
	const float left[] = {1.0f, 81.0f, 161.0f, 241.0f};
	for (int i = 0; i < 4; ++i) {
		const bool active = static_cast<int>(activeTab) == i;
		if (active) {
			drawPanel(left[i], 4, 78, 34, kPanelLight);
			drawPanel(left[i] + 5, 35, 68, 3, kAccent);
		}
		drawText(labels[i], left[i] + 5, 15, 0.27f, active ? kAccent : kMuted);
	}
}

void drawBrowseScreen() {
	drawBottomTabs();
	const AvatarCacheProgress cache = readAvatarCacheProgress();
	if (cache.running) {
		drawPanel(12, 57, 296, 165, kPanel);
		drawText(cache.downloading ? "DOWNLOADING APP ICONS" : "CHECKING SAVED ICONS",
		         24, 83, 0.34f, kAccent);
		drawText(std::to_string(cache.checked) + " / " +
		         std::to_string(cache.total) + " apps", 22, 120, 0.30f, kMuted);
		drawPanel(22, 151, 276, 14, kTrack);
		float progress = cache.total
			? static_cast<float>(cache.checked) /
			  static_cast<float>(cache.total)
			: 1.0f;
		if (cache.checked < cache.total)
			progress += cache.transfer / static_cast<float>(cache.total);
		if (progress > 0.0f)
			drawPanelFront(22, 151, 276.0f * std::min(progress, 1.0f), 14, kAccent);
		return;
	}
	if (visibleApps.empty()) {
		drawPanel(12, 57, 296, 165, kPanel);
		drawText(catalogLoading ? "FETCHING GITHUB CATALOG" : "NO MATCHING APPS",
		         29, 82, 0.38f, catalogLoading ? kAccent : kText);
		drawText(statusMessage.substr(0, 38), 22, 120, 0.29f, kMuted);
		drawText("Y  SEARCH    X  REFRESH", 42, 176, 0.30f, kAccent);
		return;
	}

	const App &app = apps[visibleApps[selectedApp]];
	drawPanel(12, 54, 296, 177, kPanel);
	drawText(app.name.substr(0, 35), 20, 61, 0.40f, kText);
	drawText("by " + app.owner.substr(0, 32), 20, 84, 0.31f, kAccent);
	drawText(std::to_string(app.stars) + " stars", 20, 103, 0.27f, kGold);
	drawText(app.repository.substr(0, 43), 20, 122, 0.23f, kMuted);
	std::string description = app.description.empty()
		? "No GitHub description was provided for this project."
		: app.description;
	drawText(description.substr(0, 240), 20, 144, 0.29f, kText, 276.0f);
	drawText("A  RELEASES     Y  SEARCH     X  REFRESH", 18, 211, 0.23f, kMuted);
}

void drawDetailsScreen() {
	drawBottomTabs();
	if (visibleApps.empty() || selectedApp >= visibleApps.size()) {
		drawText("Choose an app in Browse first.", 24, 91, 0.38f, kMuted);
		return;
	}
	const App &app = apps[visibleApps[selectedApp]];
	drawText(app.name.substr(0, 28), 14, 53, 0.44f, kText);
	drawText("SELECT A RELEASE FILE", 15, 81, 0.28f, kMuted);
	const size_t firstAsset = selectedAsset >= 3 ? selectedAsset - 2 : 0;
	for (size_t row = 0; row < 3 && firstAsset + row < app.assets.size(); ++row) {
		const size_t i = firstAsset + row;
		const float y = 97.0f + static_cast<float>(row) * 36.0f;
		const bool selected = i == selectedAsset;
		drawPanel(10, y, 300, 32, selected ? kPanelLight : kPanel);
		drawPanel(17, y + 5, 43, 22, selected ? kAccent : kTrack);
		drawText(app.assets[i].format == "cia" ? "CIA" : "3DSX",
		         23, y + 11, 0.27f, selected ? kAvatarText : kText);
		drawText(app.assets[i].name.substr(0, 26), 68, y + 5, 0.30f, kText);
		drawText(std::to_string(app.assets[i].size / 1024) + " KB",
		         68, y + 18, 0.24f, kMuted);
	}
	if (!app.assets.empty()) {
		drawPanel(10, 207, 300, 26, kAccent);
		drawText("A  DOWNLOAD & INSTALL", 82, 214, 0.30f, kBackground);
	}
}

void drawDownloadsScreen() {
	drawBottomTabs();
	drawText("DOWNLOAD QUEUE", 16, 57, 0.39f, kText);
	drawText("Current transfer and install", 16, 82, 0.30f, kMuted);
	LightLock_Lock(&downloadLock);
	const bool downloading = appDownloadInProgress;
	const float progress = appDownloadRequest.progress;
	LightLock_Unlock(&downloadLock);
	drawPanel(13, 111, 294, 10, kTrack);
	if (downloading && progress > 0.0f) {
		drawPanelFront(13, 111, 294.0f * progress, 10, kAccent);
	}
	drawText((downloading ? "DOWNLOADING ON CORE 1" : statusMessage).substr(0, 39),
	         16, 137, 0.31f, kText);
	for (size_t i = 0; i < downloadLog.size() && i < 3; ++i)
		drawText(downloadLog[i].substr(0, 43), 16, 165.0f + i * 18.0f, 0.25f, kMuted);
	drawText(downloading ? "B  CANCEL DOWNLOAD" : "L / R  SWITCH TABS",
	         16, 218, 0.25f, kAccent);
}

void drawSettingsScreen() {
	drawBottomTabs();
	drawText("COLOR THEME", 16, 59, 0.40f, kText);
	drawText("Choose a theme. Your choice is saved to SD.", 16, 87, 0.27f, kMuted);
	drawPanel(14, 116, 139, 48, darkTheme ? kPanel : kPanelLight);
	drawPanel(167, 116, 139, 48, darkTheme ? kPanelLight : kPanel);
	drawText("LIGHT", 55, 131, 0.39f, darkTheme ? kMuted : kAccent);
	drawText("DARK", 215, 131, 0.39f, darkTheme ? kAccent : kMuted);
	drawText("A / LEFT / RIGHT  CHANGE THEME", 17, 185, 0.27f, kMuted);
	drawText(statusMessage.substr(0, 40), 17, 213, 0.25f, kAccent);
}

void draw() {
	if (!textBuffer) return;
	C2D_TextBufClear(textBuffer);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	drawTopScreen();
	if (activeTab == Browse) drawBrowseScreen();
	else if (activeTab == Details) drawDetailsScreen();
	else if (activeTab == Downloads) drawDownloadsScreen();
	else drawSettingsScreen();
	C3D_FrameEnd(0);
	gspWaitForVBlank();
}

void render() {
	if (!frameDirty) return;
	draw();
	frameDirty = false;
	lastFrameTime = osGetTime();
}

void setStatus(const std::string &message) {
	statusMessage = message;
	if (downloadLog.size() > 5) downloadLog.erase(downloadLog.begin());
	downloadLog.push_back(message);
	if (message.find("successfully") != std::string::npos ||
	    message.find("installed in") != std::string::npos)
		downloadProgress = 1.0f;
	frameDirty = true;
}

struct HttpTransfer {
	FILE *file;
	std::string *memory;
	std::string label;
	std::string failure;
	DownloadRequest *request;
	u64 received;
	u64 lastUpdate;
	bool hasUpdated;
	bool cancelled;

	HttpTransfer(FILE *output, std::string *buffer, const std::string &name,
	             DownloadRequest *download)
		: file(output), memory(buffer), label(name), failure(), request(download),
		  received(0), lastUpdate(0), hasUpdated(false), cancelled(false) {}
};

size_t receiveHttpData(char *data, size_t size, size_t count, void *userData) {
	HttpTransfer *transfer = static_cast<HttpTransfer *>(userData);
	if (size && count > static_cast<size_t>(-1) / size) return 0;
	const size_t bytes = size * count;
	if (transfer->file && fwrite(data, 1, bytes, transfer->file) != bytes) {
		transfer->failure = "SD card write failed.";
		return 0;
	}
	if (transfer->memory) {
		if (transfer->memory->size() > kCatalogLimit ||
		    bytes > kCatalogLimit - transfer->memory->size()) {
			transfer->failure = "Catalog is larger than the 3DS limit.";
			return 0;
		}
		transfer->memory->append(data, bytes);
	}
	transfer->received += bytes;
	return bytes;
}

int updateHttpProgress(void *userData, curl_off_t totalDownload, curl_off_t downloaded,
                       curl_off_t totalUpload, curl_off_t uploaded) {
	(void)totalUpload;
	(void)uploaded;
	HttpTransfer *transfer = static_cast<HttpTransfer *>(userData);
	if (downloaded >= 0) transfer->received = static_cast<u64>(downloaded);
	bool cancel = false;
	if (transfer->request) {
		LightLock_Lock(&downloadLock);
		cancel = transfer->request->cancelRequested;
		if (totalDownload > 0)
			transfer->request->progress = std::min(
				0.99f, static_cast<float>(transfer->received) /
				       static_cast<float>(totalDownload));
		LightLock_Unlock(&downloadLock);
		if (transfer->request->backgroundCache) {
		const float transferProgress = totalDownload > 0
			? std::min(0.99f, static_cast<float>(transfer->received) /
			                 static_cast<float>(totalDownload))
			: 0.0f;
		AvatarCacheProgress cache = readAvatarCacheProgress();
		updateAvatarCacheProgress(true, transferProgress, cache.checked, cache.failed);
		}
	}
	if (cancel) {
		transfer->cancelled = true;
		return 1;
	}
	if (transfer->request) {
		return 0;
	}
	downloadProgress = totalDownload > 0
		? std::min(0.99f, static_cast<float>(transfer->received) /
		                 static_cast<float>(totalDownload))
		: 0.1f + static_cast<float>((transfer->received / (1024 * 32)) % 8) * 0.1f;
	return 0;
}

bool performHttp(const std::string &url, FILE *file, std::string *memory,
                 const std::string &label, DownloadRequest *request = NULL) {
	if (!networkReady) {
		return false;
	}
	CURL *curl = curl_easy_init();
	if (!curl) return false;
	HttpTransfer transfer(file, memory, label, request);
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "GH-App-Store/1.0");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 45L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receiveHttpData);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, updateHttpProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);

	const CURLcode result = curl_easy_perform(curl);
	long responseCode = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
	curl_easy_cleanup(curl);
	if (transfer.cancelled) return false;
	return transfer.failure.empty() && result == CURLE_OK &&
	       responseCode >= 200 && responseCode < 300;
}

bool executeDownloadRequest(DownloadRequest &request) {
	LightLock_Lock(&downloadLock);
	const bool cancelled = request.cancelRequested;
	LightLock_Unlock(&downloadLock);
	if (cancelled) return false;
	FILE *file = NULL;
	if (!request.path.empty()) {
		file = fopen(request.path.c_str(), "wb");
		if (!file) return false;
	}
	bool success = performHttp(request.url, file, request.memory,
	                           request.backgroundCache ? "Profile icon" : "Downloading",
	                           &request);
	if (file && fclose(file) != 0) success = false;
	if (!success && !request.path.empty()) remove(request.path.c_str());
	return success;
}

void downloadWorker(void *) {
	while (true) {
		LightLock_Lock(&downloadLock);
		const bool stop = downloadWorkerStop && downloadQueue.empty();
		DownloadRequest *request = NULL;
		if (!downloadQueue.empty()) {
			request = downloadQueue.front();
			downloadQueue.erase(downloadQueue.begin());
			activeDownloadRequest = request;
		}
		LightLock_Unlock(&downloadLock);
		if (stop) break;
		if (!request) {
			svcSleepThread(1000000);
			continue;
		}

		const bool success = executeDownloadRequest(*request);
		LightLock_Lock(&downloadLock);
		request->success = success;
		request->done = true;
		activeDownloadRequest = NULL;
		LightLock_Unlock(&downloadLock);
	}
}

void queueDownloadRequest(DownloadRequest &request) {
	LightLock_Lock(&downloadLock);
	if (workersStopping) request.cancelRequested = true;
	downloadQueue.push_back(&request);
	LightLock_Unlock(&downloadLock);
}

bool waitForDownloadRequest(DownloadRequest &request) {
	while (true) {
		LightLock_Lock(&downloadLock);
		const bool done = request.done;
		const bool success = request.success;
		LightLock_Unlock(&downloadLock);
		if (done) return success;
		svcSleepThread(1000000);
	}
}

bool downloadFile(const std::string &url, const std::string &path,
                  bool backgroundCache = false, DownloadRequest *request = NULL) {
	DownloadRequest localRequest;
	if (!request) request = &localRequest;
	request->url = url;
	request->path = path;
	request->memory = NULL;
	request->backgroundCache = backgroundCache;
	request->done = false;
	request->success = false;
	request->cancelRequested = false;
	request->progress = 0.0f;
	queueDownloadRequest(*request);
	return waitForDownloadRequest(*request);
}

void releaseAvatarTextures() {
	for (size_t i = 0; i < apps.size(); ++i) {
		if (apps[i].avatarLoaded) {
			C3D_TexDelete(&apps[i].avatarTexture);
			apps[i].avatarLoaded = false;
		}
	}
	avatarPageStart = static_cast<size_t>(-1);
}

size_t mortonIndex8(size_t x, size_t y) {
	size_t index = 0;
	for (size_t bit = 0; bit < 3; ++bit) {
		index |= ((y >> bit) & 1) << (bit * 2);
		index |= ((x >> bit) & 1) << (bit * 2 + 1);
	}
	return index;
}

bool decodeAvatarPng(const std::string &path, std::vector<u8> &tiled) {
	png_image image;
	memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&image, path.c_str())) {
		png_image_free(&image);
		return false;
	}
	if (!image.width || !image.height || image.width > 256 || image.height > 256) {
		png_image_free(&image);
		return false;
	}
	image.format = PNG_FORMAT_RGBA;
	std::vector<u8> decoded(PNG_IMAGE_SIZE(image));
	if (!png_image_finish_read(&image, NULL, decoded.data(), 0, NULL)) {
		png_image_free(&image);
		return false;
	}
	const u32 sourceWidth = image.width;
	const u32 sourceHeight = image.height;
	png_image_free(&image);

	tiled.resize(kAvatarSize * kAvatarSize * 4);
	for (u32 y = 0; y < kAvatarSize; ++y) {
		const u32 sourceY = y * sourceHeight / kAvatarSize;
		for (u32 x = 0; x < kAvatarSize; ++x) {
			const u32 sourceX = x * sourceWidth / kAvatarSize;
			const size_t source = (static_cast<size_t>(sourceY) * sourceWidth + sourceX) * 4;
			const size_t tile = (static_cast<size_t>(y / 8) * (kAvatarSize / 8) + x / 8) * 64;
			const size_t target = (tile + mortonIndex8(x & 7, y & 7)) * 4;
			tiled[target] = decoded[source + 3];
			tiled[target + 1] = decoded[source + 2];
			tiled[target + 2] = decoded[source + 1];
			tiled[target + 3] = decoded[source];
		}
	}
	return true;
}

bool uploadAvatarTexture(App &app, const u8 *tiled) {
	if (!C3D_TexInit(&app.avatarTexture, kAvatarSize, kAvatarSize, GPU_RGBA8))
		return false;
	C3D_TexUpload(&app.avatarTexture, tiled);
	C3D_TexFlush(&app.avatarTexture);
	app.avatarSubTexture.width = kAvatarSize;
	app.avatarSubTexture.height = kAvatarSize;
	app.avatarSubTexture.left = 0.0f;
	app.avatarSubTexture.top = 0.0f;
	app.avatarSubTexture.right = 1.0f;
	app.avatarSubTexture.bottom = 1.0f;
	app.avatarLoaded = true;
	return true;
}

std::string avatarCachePathFor(const std::string &key) {
	char folder[384];
	snprintf(folder, sizeof(folder), "%s/avatars", kAppRoot);
	mkdir("sdmc:/3ds/GH-App-Store", 0777);
	mkdir(folder, 0777);
	char path[512];
	snprintf(path, sizeof(path), "%s/%s.png", folder, safeComponent(key).c_str());
	return path;
}

std::string avatarCachePath(const App &app) {
	return avatarCachePathFor(app.owner.empty() ? app.slug : app.owner);
}

std::string legacyAvatarCachePath(const App &app) {
	return avatarCachePathFor(app.slug);
}

std::string avatarTextureCachePath(const App &app) {
	const std::string pngPath = avatarCachePath(app);
	return pngPath.substr(0, pngPath.size() - 4) + ".rgba";
}

std::string avatarTextureCachePathFor(const std::string &pngPath) {
	return pngPath.substr(0, pngPath.size() - 4) + ".rgba";
}

bool validAvatarTextureCache(const std::string &path) {
	struct stat info;
	if (stat(path.c_str(), &info) != 0 || info.st_size < 0 ||
	    static_cast<unsigned long>(info.st_size) !=
	        static_cast<unsigned long>(kAvatarSize * kAvatarSize * 4))
		return false;
	FILE *version = fopen((path + ".version").c_str(), "rb");
	if (!version) return false;
	char value[2] = {};
	const size_t count = fread(value, 1, sizeof(value) - 1, version);
	fclose(version);
	return count == 1 && value[0] == '2';
}

bool avatarSourceFileExists(const std::string &path) {
	struct stat info;
	return stat(path.c_str(), &info) == 0 && info.st_size > 0;
}

bool readAvatarTextureCache(const std::string &path, std::vector<u8> &tiled) {
	if (!validAvatarTextureCache(path)) return false;
	FILE *file = fopen(path.c_str(), "rb");
	if (!file) return false;
	tiled.resize(kAvatarSize * kAvatarSize * 4);
	const bool read = fread(tiled.data(), 1, tiled.size(), file) == tiled.size();
	const bool closed = fclose(file) == 0;
	return read && closed;
}

bool writeAvatarTextureCache(const std::string &path, const std::vector<u8> &tiled) {
	FILE *file = fopen(path.c_str(), "wb");
	if (!file) return false;
	const bool written = fwrite(tiled.data(), 1, tiled.size(), file) == tiled.size();
	const bool closed = fclose(file) == 0;
	if (!written || !closed) {
		remove(path.c_str());
		remove((path + ".version").c_str());
		return false;
	}
	FILE *version = fopen((path + ".version").c_str(), "wb");
	if (!version) {
		remove(path.c_str());
		return false;
	}
	const bool versionWritten = fwrite("2", 1, 1, version) == 1;
	const bool versionClosed = fclose(version) == 0;
	if (!versionWritten || !versionClosed) {
		remove(path.c_str());
		remove((path + ".version").c_str());
		return false;
	}
	return true;
}

void loadVisibleAvatars();

bool cacheAvatar(App &app) {
	if (app.avatar.empty()) return false;
	const std::string texturePath = avatarTextureCachePath(app);
	if (validAvatarTextureCache(texturePath)) return true;
	remove(texturePath.c_str());
	const std::string legacyPath = legacyAvatarCachePath(app);
	const std::string legacyTexturePath = avatarTextureCachePathFor(legacyPath);
	std::vector<u8> tiled;
	if (legacyTexturePath != texturePath &&
	    readAvatarTextureCache(legacyTexturePath, tiled)) {
		writeAvatarTextureCache(texturePath, tiled);
		return true;
	}
	const std::string pngPath = avatarCachePath(app);
	if (decodeAvatarPng(pngPath, tiled)) {
		writeAvatarTextureCache(texturePath, tiled);
		return true;
	}
	if (legacyPath != pngPath && decodeAvatarPng(legacyPath, tiled)) {
		writeAvatarTextureCache(texturePath, tiled);
		return true;
	}
	if (avatarSourceFileExists(pngPath) ||
	    (legacyPath != pngPath && avatarSourceFileExists(legacyPath))) {
		return false;
	}

	std::string url = app.avatar;
	url += url.find('?') == std::string::npos ? "?s=64" : "&s=64";
	AvatarCacheProgress cache = readAvatarCacheProgress();
	updateAvatarCacheProgress(true, 0.0f, cache.checked, cache.failed);
	const bool downloaded = downloadFile(url, pngPath, true);
	cache = readAvatarCacheProgress();
	updateAvatarCacheProgress(false, 0.0f, cache.checked, cache.failed);
	if (!downloaded) return false;
	if (!decodeAvatarPng(pngPath, tiled)) {
		remove(pngPath.c_str());
		return false;
	}
	writeAvatarTextureCache(texturePath, tiled);
	return true;
}

bool loadAvatarPixels(const PendingAvatarTexture &pending, std::vector<u8> &tiled) {
	if (readAvatarTextureCache(pending.texturePath, tiled)) return true;
	remove(pending.texturePath.c_str());
	if (pending.legacyPath != pending.pngPath) {
		const std::string legacyTexturePath =
			avatarTextureCachePathFor(pending.legacyPath);
		if (readAvatarTextureCache(legacyTexturePath, tiled)) {
			writeAvatarTextureCache(pending.texturePath, tiled);
			return true;
		}
	}
	if (decodeAvatarPng(pending.pngPath, tiled) ||
	    (pending.legacyPath != pending.pngPath &&
	     decodeAvatarPng(pending.legacyPath, tiled))) {
		writeAvatarTextureCache(pending.texturePath, tiled);
		return true;
	}
	return false;
}

void loadAvatarPage(void *) {
	for (size_t i = 0; i < pendingAvatarTextures.size(); ++i) {
		PendingAvatarTexture &pending = pendingAvatarTextures[i];
		pending.loaded = loadAvatarPixels(pending, pending.pixels);
	}
	LightLock_Lock(&avatarCacheLock);
	avatarPageLoadCompleted = true;
	LightLock_Unlock(&avatarCacheLock);
}

void cacheCatalogAvatars(void *) {
	const size_t total = avatarCacheApps.size();
	size_t failed = 0;
	LightLock_Lock(&avatarCacheLock);
	avatarCacheProgress.running = true;
	avatarCacheProgress.downloading = false;
	avatarCacheProgress.checked = 0;
	avatarCacheProgress.total = total;
	avatarCacheProgress.failed = 0;
	avatarCacheProgress.transfer = 0.0f;
	LightLock_Unlock(&avatarCacheLock);
	for (size_t i = 0; i < total; ++i) {
		LightLock_Lock(&downloadLock);
		const bool stopping = workersStopping;
		LightLock_Unlock(&downloadLock);
		if (stopping) break;
		if (!cacheAvatar(apps[avatarCacheApps[i]])) ++failed;
		updateAvatarCacheProgress(false, 0.0f, i + 1, failed);
	}
	LightLock_Lock(&avatarCacheLock);
	avatarCacheProgress.running = false;
	avatarCacheProgress.downloading = false;
	avatarCacheProgress.transfer = 0.0f;
	LightLock_Unlock(&avatarCacheLock);
}

void startAvatarCache() {
	avatarCacheApps.clear();
	std::set<std::string> cachedPaths;
	for (size_t i = 0; i < apps.size(); ++i) {
		if (apps[i].avatar.empty()) continue;
		const std::string path = avatarCachePath(apps[i]);
		if (cachedPaths.insert(path).second) avatarCacheApps.push_back(i);
	}
	LightLock_Lock(&avatarCacheLock);
	avatarCacheProgress.running = true;
	avatarCacheProgress.downloading = false;
	avatarCacheProgress.checked = 0;
	avatarCacheProgress.total = avatarCacheApps.size();
	avatarCacheProgress.failed = 0;
	avatarCacheProgress.transfer = 0.0f;
	LightLock_Unlock(&avatarCacheLock);
	avatarCacheThread = threadCreate(cacheCatalogAvatars, NULL, 0x20000, 0x32, 2, false);
	if (!avatarCacheThread) {
		LightLock_Lock(&avatarCacheLock);
		avatarCacheProgress.running = false;
		LightLock_Unlock(&avatarCacheLock);
		setStatus("Could not start the icon cache worker; showing placeholders.");
		loadVisibleAvatars();
		return;
	}
	avatarCacheFinalizePending = true;
}

void finishAvatarCacheIfReady() {
	if (!avatarCacheFinalizePending) return;
	const AvatarCacheProgress cache = readAvatarCacheProgress();
	if (cache.running) return;
	threadJoin(avatarCacheThread, U64_MAX);
	threadFree(avatarCacheThread);
	avatarCacheThread = NULL;
	avatarCacheFinalizePending = false;
	const bool cacheSaved = saveCatalogCache();
	if (cache.failed && cacheSaved) {
		char message[160];
		snprintf(message, sizeof(message),
		         "Catalog loaded; %lu profile icons unavailable until the catalog changes.",
		         static_cast<unsigned long>(cache.failed));
		setStatus(message);
	} else if (cache.failed) {
		char message[160];
		snprintf(message, sizeof(message),
		         "Catalog loaded; %lu profile icons failed and the catalog cache could not be saved.",
		         static_cast<unsigned long>(cache.failed));
		setStatus(message);
	} else if (!cacheSaved) {
		setStatus("Icons cached, but the catalog cache could not be saved.");
	}
	loadVisibleAvatars();
}

void loadVisibleAvatars() {
	const size_t pageStart = (selectedApp / 10) * 10;
	if (avatarPageStart == pageStart) return;
	if (avatarPageLoadPending || avatarCacheFinalizePending) return;
	releaseAvatarTextures();
	if (visibleApps.empty()) {
		avatarPageStart = pageStart;
		return;
	}
	pendingAvatarTextures.clear();
	const size_t pageEnd = std::min(pageStart + 10, visibleApps.size());
	for (size_t position = pageStart; position < pageEnd; ++position) {
		const size_t appIndex = visibleApps[position];
		const App &app = apps[appIndex];
		PendingAvatarTexture pending;
		pending.appIndex = appIndex;
		pending.pngPath = avatarCachePath(app);
		pending.texturePath = avatarTextureCachePath(app);
		pending.legacyPath = legacyAvatarCachePath(app);
		pendingAvatarTextures.push_back(pending);
	}
	avatarPageRequestedStart = pageStart;
	avatarPageLoadGeneration = appListGeneration;
	LightLock_Lock(&avatarCacheLock);
	avatarPageLoadCompleted = false;
	LightLock_Unlock(&avatarCacheLock);
	avatarPageLoadPending = true;
	avatarPageThread = threadCreate(loadAvatarPage, NULL, 0x20000, 0x32, 2, false);
	if (!avatarPageThread) {
		avatarPageLoadPending = false;
		setStatus("Could not start the core 2 image loader.");
		return;
	}
}

void finishAvatarPageLoadIfReady() {
	if (!avatarPageLoadPending || !avatarPageThread) return;
	LightLock_Lock(&avatarCacheLock);
	const bool completed = avatarPageLoadCompleted;
	LightLock_Unlock(&avatarCacheLock);
	if (!completed) return;
	threadJoin(avatarPageThread, U64_MAX);
	threadFree(avatarPageThread);
	avatarPageThread = NULL;
	avatarPageLoadPending = false;
	const size_t currentPage = (selectedApp / 10) * 10;
	if (avatarPageLoadGeneration != appListGeneration ||
	    avatarPageRequestedStart != currentPage) {
		loadVisibleAvatars();
		return;
	}
	const std::string previousStatus = statusMessage;
	bool failed = false;
	for (size_t i = 0; i < pendingAvatarTextures.size(); ++i) {
		PendingAvatarTexture &pending = pendingAvatarTextures[i];
		if (!pending.loaded ||
		    !uploadAvatarTexture(apps[pending.appIndex], pending.pixels.data()))
			failed = true;
	}
	avatarPageStart = avatarPageRequestedStart;
	downloadProgress = 0.0f;
	if (failed) setStatus("Some profile icons could not be loaded.");
	else statusMessage = previousStatus;
}

std::string lowercase(const std::string &value) {
	std::string result = value;
	for (size_t i = 0; i < result.size(); ++i)
		result[i] = static_cast<char>(tolower(static_cast<unsigned char>(result[i])));
	return result;
}

void applySearch() {
	++appListGeneration;
	releaseAvatarTextures();
	visibleApps.clear();
	const std::string query = lowercase(searchQuery);
	for (size_t i = 0; i < apps.size(); ++i) {
		const App &app = apps[i];
		const std::string searchable = lowercase(app.name + " " + app.owner + " " +
		                                         app.description + " " + app.repository);
		if (query.empty() || searchable.find(query) != std::string::npos)
			visibleApps.push_back(i);
	}
	selectedApp = 0;
	selectedAsset = 0;
	if (visibleApps.empty())
		setStatus(searchQuery.empty() ? "The catalog has no supported releases."
		                              : "No apps match your search.");
	else {
		char message[96];
		snprintf(message, sizeof(message), "Found %lu apps%s.",
		         static_cast<unsigned long>(visibleApps.size()),
		         searchQuery.empty() ? "" : " matching your search");
		setStatus(message);
		loadVisibleAvatars();
	}
	frameDirty = true;
}

void searchCatalog() {
	static SwkbdState keyboard;
	static char input[193];
	memset(input, 0, sizeof(input));
	if (!searchQuery.empty())
		strncpy(input, searchQuery.c_str(), sizeof(input) - 1);
	swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, 48);
	swkbdSetHintText(&keyboard, "Search app name, creator or description");
	swkbdSetInitialText(&keyboard, input);
	if (swkbdInputText(&keyboard, input, sizeof(input)) == SWKBD_BUTTON_CONFIRM) {
		searchQuery = input;
		applySearch();
	}
}

void loadCatalog() {
	if (catalogLoading) return;
	activeTab = Browse;
	catalogLoading = true;
	downloadProgress = 0.0f;
	catalogBody.clear();
	catalogRequest.url = readCatalogUrl();
	catalogRequest.path.clear();
	catalogRequest.memory = &catalogBody;
	catalogRequest.backgroundCache = false;
	catalogRequest.done = false;
	catalogRequest.success = false;
	catalogRequest.cancelRequested = false;
	catalogRequest.progress = 0.0f;
	setStatus("Connecting to the GitHub Pages catalog...");
	queueDownloadRequest(catalogRequest);
}

void parseCatalog(const std::string &body) {
	Json root;
	JsonParser parser(body);
	if (!parser.parse(root) || root.type != Json::Object) {
		catalogLoading = false;
		setStatus("The catalog JSON is invalid.");
		return;
	}
	const Json *appList = root.get("apps");
	if (!appList || appList->type != Json::Array) {
		catalogLoading = false;
		setStatus("The catalog has no apps list.");
		return;
	}
	const bool catalogUnchanged = cachedCatalogMatches(*appList);
	std::vector<App> loaded;
	for (size_t i = 0; i < appList->items.size(); ++i) {
		const Json &item = appList->items[i];
		const Json *assets = item.get("assets");
		if (item.type != Json::Object || !assets || assets->type != Json::Array) continue;
		App app;
		const Json *value = item.get("slug"); if (value) app.slug = value->stringValue();
		value = item.get("name"); if (value) app.name = value->stringValue();
		value = item.get("owner"); if (value) app.owner = value->stringValue();
		value = item.get("owner_avatar"); if (value) app.avatar = value->stringValue();
		value = item.get("description"); if (value) app.description = value->stringValue();
		value = item.get("html_url"); if (value) app.repository = value->stringValue();
		value = item.get("stars"); if (value) app.stars = value->numberValue();
		if (app.slug.empty() || app.name.empty()) continue;
		for (size_t j = 0; j < assets->items.size(); ++j) {
			const Json &entry = assets->items[j];
			Asset asset;
			const Json *field = entry.get("name"); if (field) asset.name = field->stringValue();
			field = entry.get("format"); if (field) asset.format = field->stringValue();
			field = entry.get("download_url"); if (field) asset.url = field->stringValue();
			field = entry.get("size"); if (field) asset.size = field->numberValue();
			if (!asset.url.empty() && (asset.format == "cia" || asset.format == "3dsx"))
				app.assets.push_back(asset);
		}
		if (!app.assets.empty()) loaded.push_back(app);
	}
	releaseAvatarTextures();
	++appListGeneration;
	apps.swap(loaded);
	visibleApps.clear();
	for (size_t i = 0; i < apps.size(); ++i) visibleApps.push_back(i);
	searchQuery.clear();
	catalogLoading = false;
	selectedApp = 0;
	selectedAsset = 0;
	char message[80];
	snprintf(message, sizeof(message), "Loaded %lu homebrew releases.",
	         static_cast<unsigned long>(apps.size()));
	setStatus(message);
	activeTab = Browse;
	if (catalogUnchanged) {
		setStatus("Catalog unchanged; skipping the icon download screen.");
		loadVisibleAvatars();
	} else {
		catalogCacheCandidate = body;
		startAvatarCache();
	}
	frameDirty = true;
}

void finishCatalogIfReady() {
	if (!catalogLoading) return;
	LightLock_Lock(&downloadLock);
	const bool done = catalogRequest.done;
	const bool success = catalogRequest.success;
	LightLock_Unlock(&downloadLock);
	if (!done) return;
	if (!success) {
		catalogLoading = false;
		setStatus("Could not download the GitHub Pages catalog.");
		return;
	}
	parseCatalog(catalogBody);
}

bool installCia(const std::string &path) {
	FILE *file = fopen(path.c_str(), "rb");
	if (!file) { setStatus("CIA file could not be opened."); return false; }
	Handle ciaHandle;
	Result result = AM_StartCiaInstall(MEDIATYPE_SD, &ciaHandle);
	if (R_FAILED(result)) {
		fclose(file);
		char message[80];
		snprintf(message, sizeof(message), "CIA install could not start: %08lX",
		         static_cast<unsigned long>(result));
		setStatus(message);
		return false;
	}
	u8 buffer[kTransferChunk];
	u64 offset = 0;
	bool success = true;
	while (true) {
		const size_t count = fread(buffer, 1, sizeof(buffer), file);
		if (!count) {
			if (ferror(file)) success = false;
			break;
		}
		u32 written = 0;
		result = FSFILE_Write(ciaHandle, &written, offset, buffer, static_cast<u32>(count), FS_WRITE_FLUSH);
		if (R_FAILED(result) || written != count) { success = false; break; }
		offset += written;
		char message[96];
		snprintf(message, sizeof(message), "Installing CIA: %lu KB written",
		         static_cast<unsigned long>(offset / 1024));
		statusMessage = message;
		frameDirty = true;
	}
	fclose(file);
	if (!success) {
		AM_CancelCIAInstall(ciaHandle);
		setStatus("CIA install failed; downloaded file was kept.");
		return false;
	}
	result = AM_FinishCiaInstall(ciaHandle);
	if (R_FAILED(result)) {
		char message[88];
		snprintf(message, sizeof(message), "CIA install failed: %08lX",
		         static_cast<unsigned long>(result));
		setStatus(message);
		return false;
	}
	setStatus("CIA installed successfully.");
	return true;
}

bool installDownloadedAsset(const App &app, const Asset &asset,
                            const std::string &target) {
	const std::string slug = safeComponent(app.slug);
	const std::string filename = safeComponent(asset.name);
	char message[128];
	snprintf(message, sizeof(message), "Downloaded %s (%s).", filename.c_str(), asset.format.c_str());
	setStatus(message);
	if (asset.format == "cia") return installCia(target);
	if (asset.format == "3dsx") {
		const char *hblFolder = "sdmc:/3ds";
		char destination[768];
		snprintf(destination, sizeof(destination), "%s/%s-%s", hblFolder, slug.c_str(), filename.c_str());
		FILE *source = fopen(target.c_str(), "rb");
		FILE *output = fopen(destination, "wb");
		if (!source || !output) {
			if (source) fclose(source);
			if (output) fclose(output);
			setStatus("Could not copy 3DSX into the Homebrew Launcher folder.");
			return false;
		}
		u8 buffer[kTransferChunk];
		size_t count;
		bool copied = true;
		while ((count = fread(buffer, 1, sizeof(buffer), source)) > 0) {
			if (fwrite(buffer, 1, count, output) != count) { copied = false; break; }
		}
		if (ferror(source)) copied = false;
		fclose(source);
		if (fclose(output) != 0) copied = false;
		if (!copied) {
			setStatus("3DSX copy failed.");
			return false;
		}
		snprintf(message, sizeof(message), "3DSX installed in /3ds/.");
		setStatus(message);
		return true;
	}
	setStatus("Unsupported release format.");
	return false;
}

void queueSelectedAssetDownload() {
	if (appDownloadNextAsset >= appDownloadAssets.size()) return;
	const App &app = appDownloadApp;
	const Asset &asset = appDownloadAssets[appDownloadNextAsset];
	const std::string slug = safeComponent(app.slug);
	const std::string filename = safeComponent(asset.name);
	char folder[384];
	snprintf(folder, sizeof(folder), "%s/downloads/%s", kAppRoot, slug.c_str());
	mkdir("sdmc:/3ds/GH-App-Store", 0777);
	mkdir("sdmc:/3ds/GH-App-Store/downloads", 0777);
	char appFolder[384];
	snprintf(appFolder, sizeof(appFolder), "%s/downloads", kAppRoot);
	mkdir(appFolder, 0777);
	snprintf(appFolder, sizeof(appFolder), "%s/downloads/%s", kAppRoot, slug.c_str());
	mkdir(appFolder, 0777);
	char target[768];
	snprintf(target, sizeof(target), "%s/%s", folder, filename.c_str());
	LightLock_Lock(&downloadLock);
	appDownloadRequest.url = asset.url;
	appDownloadRequest.path = target;
	appDownloadRequest.memory = NULL;
	appDownloadRequest.backgroundCache = false;
	appDownloadRequest.done = false;
	appDownloadRequest.success = false;
	appDownloadRequest.cancelRequested = false;
	appDownloadRequest.progress = 0.0f;
	appDownloadInProgress = true;
	LightLock_Unlock(&downloadLock);
	activeTab = Browse;
	setStatus("Downloading on New 3DS core 1...");
	queueDownloadRequest(appDownloadRequest);
}

void finishAppDownloadIfReady() {
	LightLock_Lock(&downloadLock);
	if (!appDownloadInProgress || !appDownloadRequest.done) {
		LightLock_Unlock(&downloadLock);
		return;
	}
	const bool success = appDownloadRequest.success;
	const bool cancelled = appDownloadRequest.cancelRequested;
	const std::string target = appDownloadRequest.path;
	appDownloadInProgress = false;
	LightLock_Unlock(&downloadLock);

	if (!success) {
		setStatus(cancelled ? "Download canceled." : "Download failed; try again.");
		appDownloadAssets.clear();
		return;
	}
	if (!installDownloadedAsset(appDownloadApp,
	                            appDownloadAssets[appDownloadNextAsset], target)) {
		appDownloadAssets.clear();
		return;
	}
	++appDownloadNextAsset;
	if (appDownloadNextAsset < appDownloadAssets.size())
		queueSelectedAssetDownload();
	else
		appDownloadAssets.clear();
}

void installSelected(bool all) {
	if (selectedApp >= visibleApps.size() || appDownloadInProgress) return;
	const App &app = apps[visibleApps[selectedApp]];
	if (app.assets.empty()) return;
	appDownloadApp = app;
	appDownloadAssets.clear();
	if (all) {
		appDownloadAssets = app.assets;
	} else if (selectedAsset < app.assets.size()) {
		appDownloadAssets.push_back(app.assets[selectedAsset]);
	}
	if (appDownloadAssets.empty()) return;
	appDownloadNextAsset = 0;
	queueSelectedAssetDownload();
}

void changeTab(int direction) {
	const int tab = (static_cast<int>(activeTab) + direction + 4) % 4;
	activeTab = static_cast<Tab>(tab);
	frameDirty = true;
}

} // namespace

int main() {
	LightLock_Init(&avatarCacheLock);
	LightLock_Init(&downloadLock);
	gfxInitDefault();
	if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE) || !C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) {
		gfxExit();
		return 1;
	}
	C2D_Prepare();
	topTarget = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	bottomTarget = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	textBuffer = C2D_TextBufNew(8192);
	if (!topTarget || !bottomTarget || !textBuffer) {
		if (textBuffer) C2D_TextBufDelete(textBuffer);
		C2D_Fini();
		C3D_Fini();
		gfxExit();
		return 1;
	}
	fsInit();
	amInit();
	bool isNew3DS = false;
	Result modelResult = APT_CheckNew3DS(&isNew3DS);
	if (R_FAILED(modelResult) || !isNew3DS) {
		setStatus("This build requires a New Nintendo 3DS.");
	} else {
		Result cpuResult = APT_SetAppCpuTimeLimit(30);
		if (R_FAILED(cpuResult)) {
			char message[80];
			snprintf(message, sizeof(message), "Could not enable core 1: %08lX",
			         static_cast<unsigned long>(cpuResult));
			setStatus(message);
		} else {
			downloadWorkerThread = threadCreate(downloadWorker, NULL, 0x10000,
			                                    0x31, 1, false);
			if (downloadWorkerThread) new3dsWorkersReady = true;
			else setStatus("Could not start the core 1 download worker.");
		}
	}
	u32 *socBuffer = static_cast<u32 *>(memalign(0x1000, kSocBufferSize));
	bool socReady = false;
	bool curlReady = false;
	if (!new3dsWorkersReady) {
		if (socBuffer) {
			free(socBuffer);
			socBuffer = NULL;
		}
	} else if (!socBuffer) {
		setStatus("Could not allocate the HTTPS network buffer.");
	} else {
		Result socResult = socInit(socBuffer, kSocBufferSize);
		if (R_FAILED(socResult)) {
			char message[80];
			snprintf(message, sizeof(message), "Network setup failed: %08lX",
			         static_cast<unsigned long>(socResult));
			setStatus(message);
			free(socBuffer);
			socBuffer = NULL;
		} else {
			socReady = true;
			CURLcode curlResult = curl_global_init(CURL_GLOBAL_DEFAULT);
			if (curlResult == CURLE_OK) {
				curlReady = true;
				networkReady = true;
			} else {
				setStatus("Could not initialize the HTTPS client.");
			}
		}
	}
	mkdir("sdmc:/3ds/GH-App-Store", 0777);
	loadSettings();
	frameDirty = true;
	if (networkReady) loadCatalog();

	while (aptMainLoop()) {
		hidScanInput();
		const u32 down = hidKeysDown();
		if (down & KEY_START) {
			if (appDownloadInProgress) {
				LightLock_Lock(&downloadLock);
				appDownloadRequest.cancelRequested = true;
				LightLock_Unlock(&downloadLock);
			}
			break;
		}
		finishAppDownloadIfReady();
		finishCatalogIfReady();
		if (avatarCacheFinalizePending) {
			finishAvatarCacheIfReady();
		}
		finishAvatarPageLoadIfReady();
		if (searchRequested && !catalogLoading && !avatarCacheFinalizePending &&
		    !avatarPageLoadPending && !appDownloadInProgress) {
			searchRequested = false;
			searchCatalog();
		}
		if (appDownloadInProgress && activeTab == Downloads && (down & KEY_B)) {
			LightLock_Lock(&downloadLock);
			appDownloadRequest.cancelRequested = true;
			LightLock_Unlock(&downloadLock);
			statusMessage = "Canceling download...";
		}
		if (down & KEY_L) changeTab(-1);
		if (down & KEY_R) changeTab(1);
		if (down & KEY_TOUCH) {
			touchPosition touch;
			hidTouchRead(&touch);
			if (touch.py < 43) {
				activeTab = static_cast<Tab>(std::min(touch.px / 80, 3));
			} else if (activeTab == Details && touch.py >= 97 && touch.py < 234) {
				if (touch.py >= 207) installSelected(false);
				else if (selectedApp < visibleApps.size()) {
					const size_t firstAsset = selectedAsset >= 3 ? selectedAsset - 2 : 0;
					for (size_t row = 0; row < 3; ++row) {
						const int rowTop = 97 + static_cast<int>(row) * 36;
						if (touch.py >= rowTop && touch.py < rowTop + 32 &&
						    firstAsset + row <
						        apps[visibleApps[selectedApp]].assets.size()) {
							selectedAsset = firstAsset + row;
							break;
						}
					}
				}
			} else if (activeTab == Settings && touch.py >= 116 &&
			           touch.py < 164) {
				darkTheme = touch.px >= 160;
				applyTheme();
				if (saveSettings()) setStatus("Theme saved to SD card.");
				else setStatus("Theme changed, but could not save settings.");
			}
		}
		if ((down & KEY_X) && !appDownloadInProgress &&
		    !avatarCacheFinalizePending) loadCatalog();
		if (activeTab == Browse) {
			const size_t oldPage = selectedApp / 10;
			if (down & KEY_RIGHT) {
				if (selectedApp + 1 < visibleApps.size()) ++selectedApp;
			}
			if (down & KEY_LEFT) {
				if (selectedApp > 0) --selectedApp;
			}
			if (down & KEY_DOWN) {
				if (selectedApp + 5 < visibleApps.size()) selectedApp += 5;
			}
			if (down & KEY_UP) {
				if (selectedApp >= 5) selectedApp -= 5;
			}
			if (selectedApp / 10 != oldPage) loadVisibleAvatars();
			if (down & KEY_A) {
				if (selectedApp < visibleApps.size()) {
					selectedAsset = 0;
					activeTab = Details;
				}
			}
			if (down & KEY_Y) searchRequested = true;
		} else if (activeTab == Details) {
			if (down & KEY_DOWN) {
				if (selectedApp < visibleApps.size() &&
				    selectedAsset + 1 < apps[visibleApps[selectedApp]].assets.size())
					++selectedAsset;
			}
			if (down & KEY_UP) {
				if (selectedAsset > 0) --selectedAsset;
			}
			if (down & KEY_A) installSelected(false);
			if (down & KEY_Y) installSelected(true);
			if (down & KEY_B) { activeTab = Browse; frameDirty = true; }
		} else if (activeTab == Settings) {
			if (down & KEY_LEFT) {
				darkTheme = false;
				applyTheme();
				if (saveSettings()) setStatus("Light theme saved to SD card.");
				else setStatus("Theme changed, but could not save settings.");
			} else if (down & KEY_RIGHT) {
				darkTheme = true;
				applyTheme();
				if (saveSettings()) setStatus("Dark theme saved to SD card.");
				else setStatus("Theme changed, but could not save settings.");
			} else if (down & KEY_A) {
				darkTheme = !darkTheme;
				applyTheme();
				if (saveSettings()) setStatus("Theme saved to SD card.");
				else setStatus("Theme changed, but could not save settings.");
			} else if (down & KEY_B) {
				activeTab = Browse;
				frameDirty = true;
			}
		} else if (down & KEY_B) {
			activeTab = Browse;
			frameDirty = true;
		}
	if (down != 0) frameDirty = true;
	const AvatarCacheProgress cache = readAvatarCacheProgress();
	const bool transferActive = catalogLoading || appDownloadInProgress ||
	                            cache.running || avatarPageLoadPending ||
	                            avatarCacheFinalizePending;
	const u64 now = osGetTime();
	if (frameDirty || (transferActive && now - lastFrameTime >= 100))
		render();
	else if (down == 0) svcSleepThread(1666666);
	}

	if (downloadWorkerThread) {
		LightLock_Lock(&downloadLock);
		workersStopping = true;
		if (appDownloadInProgress) appDownloadRequest.cancelRequested = true;
		catalogRequest.cancelRequested = true;
		if (activeDownloadRequest) activeDownloadRequest->cancelRequested = true;
		for (size_t i = 0; i < downloadQueue.size(); ++i)
			downloadQueue[i]->cancelRequested = true;
		LightLock_Unlock(&downloadLock);
	}
	if (avatarCacheThread) {
		threadJoin(avatarCacheThread, U64_MAX);
		threadFree(avatarCacheThread);
		avatarCacheThread = NULL;
		avatarCacheFinalizePending = false;
	}
	if (avatarPageThread) {
		threadJoin(avatarPageThread, U64_MAX);
		threadFree(avatarPageThread);
		avatarPageThread = NULL;
		avatarPageLoadPending = false;
	}
	if (downloadWorkerThread) {
		LightLock_Lock(&downloadLock);
		downloadWorkerStop = true;
		LightLock_Unlock(&downloadLock);
		threadJoin(downloadWorkerThread, U64_MAX);
		threadFree(downloadWorkerThread);
		downloadWorkerThread = NULL;
	}
	releaseAvatarTextures();
	if (curlReady) curl_global_cleanup();
	if (socReady) socExit();
	if (socBuffer) free(socBuffer);
	amExit();
	fsExit();
	C2D_TextBufDelete(textBuffer);
	C3D_RenderTargetDelete(topTarget);
	C3D_RenderTargetDelete(bottomTarget);
	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
}
