#include <3ds.h>
#include <citro2d.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include <sys/stat.h>

namespace {

const char *kPagesRoot = "https://lucgei231.github.io/3DS-GH-APPSTORE/";
const char *kAppRoot = "sdmc:/3ds/GH-App-Store";
const size_t kCatalogLimit = 2 * 1024 * 1024;
const u32 kTransferChunk = 0x1000;
const u64 kHttpResponseTimeout = 30ULL * 1000 * 1000 * 1000;
const u32 kHttpStateReadyToDownload = 0x8;
const u32 kHttpStateFinished = 0xA;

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

	App() : stars(0) {}
};

enum Tab { Browse = 0, Details = 1, Downloads = 2 };

std::vector<App> apps;
std::vector<std::string> downloadLog;
C3D_RenderTarget *topTarget;
C3D_RenderTarget *bottomTarget;
C2D_TextBuf textBuffer;
Tab activeTab = Browse;
size_t selectedApp = 0;
size_t selectedAsset = 0;
std::string statusMessage = "Press X to refresh the catalog.";
float downloadProgress = 0.0f;
bool catalogLoading = false;

const u32 kBackground = C2D_Color32(13, 21, 34, 255);
const u32 kPanel = C2D_Color32(25, 37, 54, 255);
const u32 kPanelLight = C2D_Color32(35, 51, 70, 255);
const u32 kAccent = C2D_Color32(79, 220, 170, 255);
const u32 kGold = C2D_Color32(255, 197, 91, 255);
const u32 kText = C2D_Color32(243, 247, 252, 255);
const u32 kMuted = C2D_Color32(151, 171, 190, 255);
const u32 kTrack = C2D_Color32(53, 70, 88, 255);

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
	if (wrapWidth > 0.0f)
		C2D_DrawText(&text, C2D_WithColor | C2D_WordWrap, x, y, 0.9f, scale, scale,
		             color, wrapWidth);
	else
		C2D_DrawText(&text, C2D_WithColor, x, y, 0.9f, scale, scale, color);
}

void drawPanel(float x, float y, float width, float height, u32 color) {
	C2D_DrawRectSolid(x, y, 0.7f, width, height, color);
}

void drawPanelFront(float x, float y, float width, float height, u32 color) {
	C2D_DrawRectSolid(x, y, 0.8f, width, height, color);
}

void drawTopScreen() {
	C2D_TargetClear(topTarget, kBackground);
	C2D_SceneBegin(topTarget);
	drawPanel(0, 0, 400, 7, kAccent);
	drawText("GH  /  APP STORE", 19, 17, 0.48f, kText);
	drawText("NINTENDO 3DS HOMEBREW", 267, 23, 0.31f, kMuted);
	drawPanel(17, 54, 366, 166, kPanel);

	if (apps.empty() || selectedApp >= apps.size()) {
		C2D_DrawCircleSolid(76, 115, 0.8f, 35, avatarColor(0));
		drawText("GH", 58, 103, 0.75f, kText);
		drawText(catalogLoading ? "LOADING THE CATALOG" : "A HOME FOR 3DS HOMEBREW",
		         125, 78, 0.46f, kAccent);
		drawText("Discover community-made apps,", 125, 108, 0.40f, kText);
		drawText("games and tools from GitHub.", 125, 128, 0.40f, kText);
		drawText(statusMessage.substr(0, 37), 125, 160, 0.31f,
		         catalogLoading ? kAccent : kMuted);
		drawPanel(125, 190, 238, 8, kTrack);
		if (catalogLoading && downloadProgress > 0.0f)
			drawPanelFront(125, 190, 238.0f * downloadProgress, 8, kAccent);
		drawText(catalogLoading ? "PLEASE WAIT" : "PRESS X TO LOAD / REFRESH",
		         125, 205, 0.28f, kMuted);
	} else {
		const App &app = apps[selectedApp];
		C2D_DrawCircleSolid(73, 115, 0.8f, 36, avatarColor(selectedApp));
		std::string initials = app.owner.empty() ? "?" : app.owner.substr(0, 1);
		drawText(initials, 60, 98, 0.85f, kText);
		drawText(app.name.substr(0, 21), 127, 73, 0.55f, kText);
		drawText("by " + app.owner.substr(0, 30), 128, 101, 0.38f, kAccent);
		std::string description = app.description.empty()
			? "A community-made Nintendo 3DS homebrew project."
			: app.description;
		description = description.substr(0, 120);
		drawText(description, 128, 127, 0.34f, kMuted, 238.0f);
		drawPanel(128, 180, 95, 25, kPanelLight);
		drawText("STARRED  " + std::to_string(app.stars), 136, 186, 0.31f, kGold);
		drawPanel(230, 180, 135, 25, kPanelLight);
		drawText(std::to_string(app.assets.size()) + " RELEASE FILES",
		         238, 186, 0.29f, kAccent);
	}

	drawText("A  DETAILS", 22, 225, 0.30f, kMuted);
	drawText("X  REFRESH", 143, 225, 0.30f, kMuted);
	drawText("L / R  TABS", 286, 225, 0.30f, kMuted);
}

void drawAvatarBadge(const App &app, size_t index, float x, float y) {
	C2D_DrawCircleSolid(x + 21, y + 20, 0.8f, 18, avatarColor(index));
	std::string initials = app.owner.empty() ? "?" : app.owner.substr(0, 1);
	drawText(initials, x + 14, y + 11, 0.47f, kText);
}

void drawBottomTabs() {
	C2D_TargetClear(bottomTarget, kBackground);
	C2D_SceneBegin(bottomTarget);
	drawPanel(0, 0, 320, 240, kBackground);
	drawPanel(0, 0, 320, 43, kPanel);
	const char *labels[] = {"BROWSE", "DETAILS", "DOWNLOADS"};
	const float left[] = {5.0f, 109.0f, 213.0f};
	for (int i = 0; i < 3; ++i) {
		const bool active = static_cast<int>(activeTab) == i;
		if (active) {
			drawPanel(left[i], 4, 102, 34, kPanelLight);
			drawPanel(left[i] + 7, 35, 88, 3, kAccent);
		}
		drawText(labels[i], left[i] + 9, 15, 0.34f, active ? kAccent : kMuted);
	}
}

void drawBrowseScreen() {
	drawBottomTabs();
	if (apps.empty()) {
		drawPanel(12, 57, 296, 165, kPanel);
		C2D_DrawCircleSolid(160, 105, 0.8f, 25, avatarColor(0));
		drawText("3DS", 139, 93, 0.55f, kText);
		drawText(catalogLoading ? "FETCHING GITHUB CATALOG" : "YOUR NEXT FAVORITE APP",
		         43, 139, 0.37f, catalogLoading ? kAccent : kText);
		drawText(statusMessage.substr(0, 39), 20, 169, 0.29f, kMuted);
		drawText(catalogLoading ? "Please wait..." : "Press X to load or refresh.",
		         44, 196, 0.30f, kAccent);
		return;
	}

	const size_t pageStart = (selectedApp / 10) * 10;
	for (size_t cell = 0; cell < 10 && pageStart + cell < apps.size(); ++cell) {
		const size_t index = pageStart + cell;
		const size_t row = cell / 5;
		const size_t column = cell % 5;
		const float x = 5.0f + static_cast<float>(column) * 63.0f;
		const float y = 50.0f + static_cast<float>(row) * 91.0f;
		const bool selected = index == selectedApp;
		drawPanel(x, y, 60, 86, selected ? kPanelLight : kPanel);
		if (selected) {
			drawPanel(x, y, 60, 3, kAccent);
		}
		drawAvatarBadge(apps[index], index, x + 9, y + 5);
		drawText(apps[index].name.substr(0, 10), x + 3, y + 48, 0.29f,
		         selected ? kText : kMuted);
		drawText(apps[index].owner.substr(0, 9), x + 3, y + 64, 0.25f, kMuted);
		drawText(std::to_string(apps[index].stars) + " stars", x + 3, y + 76, 0.22f, kGold);
	}
}

void drawDetailsScreen() {
	drawBottomTabs();
	if (apps.empty() || selectedApp >= apps.size()) {
		drawText("Choose an app in Browse first.", 24, 91, 0.38f, kMuted);
		return;
	}
	const App &app = apps[selectedApp];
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
		         23, y + 11, 0.27f, selected ? kBackground : kText);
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
	drawPanel(13, 111, 294, 10, kTrack);
	if (downloadProgress > 0.0f) {
		drawPanelFront(13, 111, 294.0f * downloadProgress, 10, kAccent);
	}
	drawText(statusMessage.substr(0, 39), 16, 137, 0.31f, kText);
	for (size_t i = 0; i < downloadLog.size() && i < 3; ++i)
		drawText(downloadLog[i].substr(0, 43), 16, 165.0f + i * 18.0f, 0.25f, kMuted);
}

void draw() {
	if (!textBuffer) return;
	C2D_TextBufClear(textBuffer);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	drawTopScreen();
	if (activeTab == Browse) drawBrowseScreen();
	else if (activeTab == Details) drawDetailsScreen();
	else drawDownloadsScreen();
	C3D_FrameEnd(0);
	gspWaitForVBlank();
}

void render() {
	draw();
}

void setStatus(const std::string &message) {
	statusMessage = message;
	if (downloadLog.size() > 5) downloadLog.erase(downloadLog.begin());
	downloadLog.push_back(message);
	if (message.find("successfully") != std::string::npos ||
	    message.find("installed in") != std::string::npos)
		downloadProgress = 1.0f;
	render();
}

std::string absoluteRedirect(const std::string &base, const std::string &location) {
	if (location.compare(0, 7, "http://") == 0 || location.compare(0, 8, "https://") == 0)
		return location;
	const size_t scheme = base.find("://");
	if (scheme == std::string::npos) return location;
	const size_t hostEnd = base.find('/', scheme + 3);
	const std::string origin = hostEnd == std::string::npos ? base : base.substr(0, hostEnd);
	if (!location.empty() && location[0] == '/') return origin + location;
	const size_t pathEnd = base.rfind('/');
	return (pathEnd == std::string::npos || pathEnd < scheme + 3 ? origin : base.substr(0, pathEnd + 1)) + location;
}

Result getHttpRequestError(httpcContext &context, u32 &requestError) {
	u32 *commandBuffer = getThreadCommandBuffer();
	commandBuffer[0] = IPC_MakeHeader(0x7, 1, 0);
	commandBuffer[1] = context.httphandle;

	Result result = svcSendSyncRequest(context.servhandle);
	if (R_FAILED(result)) return result;
	requestError = commandBuffer[2];
	return commandBuffer[1];
}

bool openHttp(const std::string &initialUrl, httpcContext &context, std::string &finalUrl) {
	std::string url = initialUrl;
	for (int redirects = 0; redirects <= 5; ++redirects) {
		Result result = httpcOpenContext(&context, HTTPC_METHOD_GET, url.c_str(), 1);
		if (R_FAILED(result)) {
			char message[80];
			snprintf(message, sizeof(message), "HTTP open failed: %08lX", static_cast<unsigned long>(result));
			setStatus(message);
			return false;
		}
		if (url.compare(0, 8, "https://") == 0) {
			result = httpcSetSSLOpt(&context, SSLCOPT_DisableVerify);
			if (R_FAILED(result)) {
				httpcCloseContext(&context);
				char message[80];
				snprintf(message, sizeof(message), "HTTPS setup failed: %08lX",
				         static_cast<unsigned long>(result));
				setStatus(message);
				return false;
			}
		}
		httpcAddRequestHeaderField(&context, "User-Agent", "GH-App-Store/1.0");
		result = httpcBeginRequest(&context);
		if (R_FAILED(result)) {
			httpcCloseContext(&context);
			char message[80];
			snprintf(message, sizeof(message), "HTTP request failed: %08lX", static_cast<unsigned long>(result));
			setStatus(message);
			return false;
		}
		const u64 requestStarted = osGetTime();
		HTTPC_RequestStatus requestState;
		u32 code = 0;
		do {
			result = httpcGetRequestState(&context, &requestState);
			if (R_FAILED(result)) {
				httpcCancelConnection(&context);
				httpcCloseContext(&context);
				char message[80];
				snprintf(message, sizeof(message), "HTTP state failed: %08lX",
				         static_cast<unsigned long>(result));
				setStatus(message);
				return false;
			}
			const u32 stateValue = static_cast<u32>(requestState);
			if (stateValue >= kHttpStateReadyToDownload &&
			    stateValue <= kHttpStateFinished) {
				result = httpcGetResponseStatusCode(&context, &code);
				if (R_SUCCEEDED(result)) break;
				if (stateValue >= 9) {
					u32 requestError = 0;
					Result requestErrorResult = getHttpRequestError(context, requestError);
					httpcCancelConnection(&context);
					httpcCloseContext(&context);
					char message[96];
					if (R_SUCCEEDED(requestErrorResult))
						snprintf(message, sizeof(message), "HTTP request error: %08lX",
						         static_cast<unsigned long>(requestError));
					else
						snprintf(message, sizeof(message), "HTTP status failed: %08lX (%08lX)",
						         static_cast<unsigned long>(result),
						         static_cast<unsigned long>(requestErrorResult));
					setStatus(message);
					return false;
				}
			} else if (stateValue > kHttpStateFinished) {
				httpcCancelConnection(&context);
				httpcCloseContext(&context);
				char message[80];
				snprintf(message, sizeof(message), "Unexpected HTTP state: %lu",
				         static_cast<unsigned long>(stateValue));
				setStatus(message);
				return false;
			}
			if (osGetTime() - requestStarted >= kHttpResponseTimeout / 1000000) {
				httpcCancelConnection(&context);
				httpcCloseContext(&context);
				setStatus("Timed out waiting for the HTTP response.");
				return false;
			}
			svcSleepThread(1000000);
		} while (true);

		if (code >= 300 && code <= 399) {
			char location[2048];
			result = httpcGetResponseHeader(&context, "Location", location, sizeof(location));
			httpcCancelConnection(&context);
			httpcCloseContext(&context);
			if (R_FAILED(result) || redirects == 5) {
				setStatus("The download redirect could not be followed.");
				return false;
			}
			url = absoluteRedirect(url, location);
			continue;
		}
		if (code < 200 || code >= 300) {
			httpcCancelConnection(&context);
			httpcCloseContext(&context);
			char message[80];
			snprintf(message, sizeof(message), "Server returned HTTP %lu.", static_cast<unsigned long>(code));
			setStatus(message);
			return false;
		}
		finalUrl = url;
		return true;
	}
	setStatus("Too many download redirects.");
	return false;
}

bool receiveHttp(httpcContext &context, FILE *file, std::string *memory, const std::string &label) {
	u8 buffer[kTransferChunk];
	u32 reportedSize = 0;
	httpcGetDownloadSizeState(&context, NULL, &reportedSize);
	u64 received = 0;
	Result result;
	do {
		u32 amount = 0;
		result = httpcDownloadData(&context, buffer, sizeof(buffer), &amount);
		if (amount) {
			if (file && fwrite(buffer, 1, amount, file) != amount) {
				setStatus("SD card write failed.");
				return false;
			}
			if (memory) {
				if (memory->size() + amount > kCatalogLimit) {
					setStatus("Catalog is larger than the 3DS limit.");
					return false;
				}
				memory->append(reinterpret_cast<const char *>(buffer), amount);
			}
			received += amount;
			downloadProgress = reportedSize
				? std::min(0.99f, static_cast<float>(received) / reportedSize)
				: 0.1f + static_cast<float>((received / (1024 * 32)) % 8) * 0.1f;
			static u64 lastUpdate = 0;
			const u64 now = osGetTime();
			if (now - lastUpdate >= 300 || received == amount) {
				lastUpdate = now;
				char progress[100];
				if (reportedSize)
					snprintf(progress, sizeof(progress), "%s %lu%% (%lu KB)", label.c_str(),
					         static_cast<unsigned long>(received * 100 / reportedSize),
					         static_cast<unsigned long>(received / 1024));
				else
					snprintf(progress, sizeof(progress), "%s %lu KB", label.c_str(),
					         static_cast<unsigned long>(received / 1024));
				statusMessage = progress;
				draw();
			}
		}
	} while (result == static_cast<Result>(HTTPC_RESULTCODE_DOWNLOADPENDING));
	if (R_FAILED(result)) {
		char message[80];
		snprintf(message, sizeof(message), "Download failed: %08lX", static_cast<unsigned long>(result));
		setStatus(message);
		return false;
	}
	return true;
}

bool downloadString(const std::string &url, std::string &out) {
	httpcContext context;
	std::string finalUrl;
	if (!openHttp(url, context, finalUrl)) return false;
	const bool success = receiveHttp(context, NULL, &out, "Catalog");
	if (!success) httpcCancelConnection(&context);
	httpcCloseContext(&context);
	return success;
}

bool downloadFile(const std::string &url, const std::string &path) {
	FILE *file = fopen(path.c_str(), "wb");
	if (!file) {
		setStatus("Could not create the download file on SD.");
		return false;
	}
	httpcContext context;
	std::string finalUrl;
	bool success = openHttp(url, context, finalUrl);
	if (success) {
		success = receiveHttp(context, file, NULL, "Downloading");
		if (!success) httpcCancelConnection(&context);
		httpcCloseContext(&context);
	}
	if (fclose(file) != 0) {
		setStatus("Could not finish writing to the SD card.");
		success = false;
	}
	if (!success) remove(path.c_str());
	return success;
}

void loadCatalog() {
	activeTab = Browse;
	catalogLoading = true;
	downloadProgress = 0.0f;
	setStatus("Connecting to the GitHub Pages catalog...");
	std::string body;
	if (!downloadString(readCatalogUrl(), body)) {
		catalogLoading = false;
		draw();
		return;
	}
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
	apps.swap(loaded);
	catalogLoading = false;
	selectedApp = 0;
	selectedAsset = 0;
	char message[80];
	snprintf(message, sizeof(message), "Loaded %lu homebrew releases.",
	         static_cast<unsigned long>(apps.size()));
	setStatus(message);
	activeTab = Browse;
	draw();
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
		draw();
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

bool installAsset(const App &app, const Asset &asset) {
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
	setStatus("Starting download...");
	if (!downloadFile(asset.url, target)) return false;
	char message[128];
	snprintf(message, sizeof(message), "Downloaded %s (%s).", filename.c_str(), asset.format.c_str());
	setStatus(message);
	if (asset.format == "cia") return installCia(target);
	if (asset.format == "3dsx") {
		const char *hblFolder = "sdmc:/3ds";
		char destination[768];
		snprintf(destination, sizeof(destination), "%s/%s-%s", hblFolder, slug.c_str(), filename.c_str());
		FILE *source = fopen(target, "rb");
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

void installSelected(bool all) {
	if (selectedApp >= apps.size()) return;
	activeTab = Downloads;
	draw();
	const App &app = apps[selectedApp];
	bool attempted = false;
	for (size_t i = 0; i < app.assets.size(); ++i) {
		if (all || i == selectedAsset) {
			attempted = true;
			if (!installAsset(app, app.assets[i]) && !all) break;
		}
	}
	if (!attempted) setStatus("This release has no supported CIA or 3DSX files.");
}

void changeTab(int direction) {
	const int tab = (static_cast<int>(activeTab) + direction + 3) % 3;
	activeTab = static_cast<Tab>(tab);
	draw();
}

} // namespace

int main() {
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
	httpcInit(0);
	mkdir("sdmc:/3ds/GH-App-Store", 0777);
	draw();
	loadCatalog();

	while (aptMainLoop()) {
		hidScanInput();
		const u32 down = hidKeysDown();
		if (down & KEY_START) break;
		if (down & KEY_L) changeTab(-1);
		if (down & KEY_R) changeTab(1);
		if (down & KEY_TOUCH) {
			touchPosition touch;
			hidTouchRead(&touch);
			if (touch.py < 43) {
				activeTab = touch.px < 106 ? Browse : (touch.px < 212 ? Details : Downloads);
			} else if (activeTab == Browse && !apps.empty() && touch.py >= 50) {
				const size_t column = touch.px / 63;
				const size_t row = (touch.py - 50) / 91;
				const size_t index = (selectedApp / 10) * 10 + row * 5 + column;
				if (column < 5 && row < 2 && index < apps.size()) {
					selectedApp = index;
					selectedAsset = 0;
					activeTab = Details;
				}
			} else if (activeTab == Details && touch.py >= 97 && touch.py < 234) {
				if (touch.py >= 207) installSelected(false);
				else if (selectedApp < apps.size()) {
					const size_t firstAsset = selectedAsset >= 3 ? selectedAsset - 2 : 0;
					for (size_t row = 0; row < 3; ++row) {
						const int rowTop = 97 + static_cast<int>(row) * 36;
						if (touch.py >= rowTop && touch.py < rowTop + 32 &&
						    firstAsset + row < apps[selectedApp].assets.size()) {
							selectedAsset = firstAsset + row;
							break;
						}
					}
				}
			}
		}
		if (down & KEY_X) loadCatalog();
		if (activeTab == Browse) {
			if (down & KEY_RIGHT) {
				if (selectedApp + 1 < apps.size()) ++selectedApp;
			}
			if (down & KEY_LEFT) {
				if (selectedApp > 0) --selectedApp;
			}
			if (down & KEY_DOWN) {
				if (selectedApp + 5 < apps.size()) selectedApp += 5;
			}
			if (down & KEY_UP) {
				if (selectedApp >= 5) selectedApp -= 5;
			}
			if (down & KEY_A) {
				if (selectedApp < apps.size()) {
					selectedAsset = 0;
					activeTab = Details;
				}
			}
			if (down & KEY_Y) installSelected(true);
		} else if (activeTab == Details) {
			if (down & KEY_DOWN) {
				if (selectedApp < apps.size() && selectedAsset + 1 < apps[selectedApp].assets.size())
					++selectedAsset;
			}
			if (down & KEY_UP) {
				if (selectedAsset > 0) --selectedAsset;
			}
			if (down & KEY_A) installSelected(false);
			if (down & KEY_Y) installSelected(true);
			if (down & KEY_B) { activeTab = Browse; draw(); }
		} else if (down & KEY_B) {
			activeTab = Browse;
			draw();
		}
		render();
	}

	httpcExit();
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
