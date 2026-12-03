#include <3ds.h>
#include <png.h>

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
const u32 kTransferChunk = 0x8000;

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
std::vector<u16> pageAvatars;
size_t avatarPage = static_cast<size_t>(-1);
PrintConsole *topConsole;
PrintConsole *bottomConsole;
Tab activeTab = Browse;
size_t selectedApp = 0;
size_t selectedAsset = 0;
std::string statusMessage = "Press X to refresh the catalog.";

void drawAvatar(size_t index, int x, int y);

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

void draw() {
	consoleSelect(topConsole);
	consoleClear();
	printf("GITHUB APP STORE\n");
	printf("================\n\n");
	if (!apps.empty() && selectedApp < apps.size()) {
		const App &app = apps[selectedApp];
		printf("%s\n", app.name.c_str());
		printf("%s  |  %lu stars\n\n", app.owner.c_str(), app.stars);
		printf("%s\n\n", app.description.c_str());
		printf("Repository: %s\n", app.repository.c_str());
		printf("Release assets: %u\n", static_cast<unsigned int>(app.assets.size()));
	} else {
		printf("A community catalog of\n");
		printf("Nintendo 3DS homebrew.\n\n");
		printf("Catalog: %s\n\n", readCatalogUrl().c_str());
	}
	printf("\n");
	printf("A  Select / install\n");
	printf("B  Back\n");
	printf("X  Refresh catalog\n");
	printf("L/R  Switch tabs\n");
	printf("START  Exit\n");

	consoleSelect(bottomConsole);
	consoleClear();
	printf("[%s] [%s] [%s]\n\n",
	       activeTab == Browse ? "BROWSE" : "Browse",
	       activeTab == Details ? "DETAILS" : "Details",
	       activeTab == Downloads ? "DOWNLOADS" : "Downloads");

	if (activeTab == Browse) {
		if (apps.empty()) {
			printf("No apps loaded.\nPress X to fetch\ncatalog from GitHub Pages.\n");
		} else {
			const size_t pageStart = (selectedApp / 10) * 10;
			printf("5-column grid  (%lu/%lu)\n\n",
			       static_cast<unsigned long>(selectedApp + 1),
			       static_cast<unsigned long>(apps.size()));
			for (size_t row = 0; row < 2; ++row) {
				const size_t rowStart = pageStart + row * 5;
				for (size_t col = 0; col < 5; ++col) {
					const size_t index = rowStart + col;
					if (index >= apps.size()) continue;
					const int titleLine = row == 0 ? 11 : 24;
					const int ownerLine = titleLine + 1;
					printf("\x1b[%d;%dH%c%-7.7s", titleLine, static_cast<int>(col * 8 + 1),
					       index == selectedApp ? '>' : ' ', apps[index].name.c_str());
					printf("\x1b[%d;%dH%-8.8s", ownerLine, static_cast<int>(col * 8 + 1),
					       apps[index].owner.c_str());
				}
			}
			printf("\x1b[28;1HD-pad: move  A: details  Y: all");
		}
	} else if (activeTab == Details) {
		if (!apps.empty() && selectedApp < apps.size()) {
			const App &app = apps[selectedApp];
			printf("%s\nby %s\n\n", app.name.c_str(), app.owner.c_str());
			printf("Choose release asset:\n");
			for (size_t i = 0; i < app.assets.size(); ++i) {
				printf("%c %s  %s  %lu KB\n", i == selectedAsset ? '>' : ' ',
				       app.assets[i].format.c_str(), app.assets[i].name.c_str(),
				       app.assets[i].size / 1024);
			}
			printf("\nA: download and install\n");
			printf("Y: install all formats\n");
		} else printf("Select an app from Browse.\n");
	} else {
		printf("Install activity\n\n");
		for (size_t i = 0; i < downloadLog.size(); ++i)
			printf("%s\n", downloadLog[i].c_str());
		printf("\n%s\n", statusMessage.c_str());
	}
	if (activeTab == Browse && !apps.empty()) {
		const size_t pageStart = (selectedApp / 10) * 10;
		for (size_t i = 0; i < 10 && pageStart + i < apps.size(); ++i)
			drawAvatar(i, static_cast<int>(i % 5) * 64 + 8,
			           static_cast<int>(i / 5) * 100 + 32);
	}
	consoleSelect(topConsole);
	gfxFlushBuffers();
	gfxSwapBuffers();
	gspWaitForVBlank();
}

void setStatus(const std::string &message) {
	statusMessage = message;
	if (downloadLog.size() > 5) downloadLog.erase(downloadLog.begin());
	downloadLog.push_back(message);
	draw();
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
		httpcAddRequestHeaderField(&context, "User-Agent", "GH-App-Store/1.0");
		result = httpcBeginRequest(&context);
		if (R_FAILED(result)) {
			httpcCloseContext(&context);
			char message[80];
			snprintf(message, sizeof(message), "HTTP request failed: %08lX", static_cast<unsigned long>(result));
			setStatus(message);
			return false;
		}
		u32 code = 0;
		result = httpcGetResponseStatusCode(&context, &code);
		if (R_FAILED(result)) {
			httpcCloseContext(&context);
			setStatus("Could not read the HTTP response.");
			return false;
		}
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

void drawAvatar(size_t index, int x, int y) {
	const size_t offset = index * 48 * 48;
	if (pageAvatars.size() < offset + 48 * 48) return;
	u8 *frame = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
	for (int py = 0; py < 48; ++py) {
		for (int px = 0; px < 48; ++px) {
			const u16 pixel = pageAvatars[offset + py * 48 + px];
			const size_t position = (static_cast<size_t>(x + px) * 240 + 239 - (y + py)) * 3;
			frame[position] = static_cast<u8>((pixel & 0x1f) << 3);
			frame[position + 1] = static_cast<u8>(((pixel >> 5) & 0x3f) << 2);
			frame[position + 2] = static_cast<u8>(((pixel >> 11) & 0x1f) << 3);
		}
	}
}

void loadVisibleAvatars() {
	if (apps.empty()) return;
	const size_t page = selectedApp / 10;
	if (page == avatarPage) return;
	avatarPage = page;
	pageAvatars.assign(10 * 48 * 48, 0);
	const size_t pageStart = page * 10;
	for (size_t i = 0; i < 10 && pageStart + i < apps.size(); ++i) {
		const std::string &avatarUrl = apps[pageStart + i].avatar;
		if (avatarUrl.empty()) continue;
		std::string url = avatarUrl;
		url += url.find('?') == std::string::npos ? "?size=64" : "&size=64";
		std::string encoded;
		if (!downloadString(url, encoded)) continue;
		png_image image;
		memset(&image, 0, sizeof(image));
		image.version = PNG_IMAGE_VERSION;
		if (!png_image_begin_read_from_memory(&image, encoded.data(), encoded.size())) {
			png_image_free(&image);
			continue;
		}
		if (image.width == 0 || image.height == 0 || image.width > 512 || image.height > 512) {
			png_image_free(&image);
			continue;
		}
		image.format = PNG_FORMAT_RGBA;
		std::vector<png_byte> rgba(PNG_IMAGE_SIZE(image));
		if (!png_image_finish_read(&image, NULL, rgba.data(), 0, NULL)) {
			png_image_free(&image);
			continue;
		}
		for (int y = 0; y < 48; ++y) {
			const png_uint_32 sourceY = static_cast<png_uint_32>(y) * image.height / 48;
			for (int x = 0; x < 48; ++x) {
				const png_uint_32 sourceX = static_cast<png_uint_32>(x) * image.width / 48;
				const size_t source = (static_cast<size_t>(sourceY) * image.width + sourceX) * 4;
				const size_t target = i * 48 * 48 + y * 48 + x;
				const png_byte alpha = rgba[source + 3];
				const png_byte red = static_cast<png_byte>((rgba[source] * alpha + 24 * (255 - alpha)) / 255);
				const png_byte green = static_cast<png_byte>((rgba[source + 1] * alpha + 32 * (255 - alpha)) / 255);
				const png_byte blue = static_cast<png_byte>((rgba[source + 2] * alpha + 48 * (255 - alpha)) / 255);
				pageAvatars[target] = static_cast<u16>(((red >> 3) << 11) |
					((green >> 2) << 5) | (blue >> 3));
			}
		}
		png_image_free(&image);
		draw();
	}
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
	setStatus("Connecting to the GitHub Pages catalog...");
	std::string body;
	if (!downloadString(readCatalogUrl(), body)) return;
	Json root;
	JsonParser parser(body);
	if (!parser.parse(root) || root.type != Json::Object) {
		setStatus("The catalog JSON is invalid.");
		return;
	}
	const Json *appList = root.get("apps");
	if (!appList || appList->type != Json::Array) {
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
	selectedApp = 0;
	selectedAsset = 0;
	avatarPage = static_cast<size_t>(-1);
	char message[80];
	snprintf(message, sizeof(message), "Loaded %lu homebrew releases.",
	         static_cast<unsigned long>(apps.size()));
	setStatus(message);
	activeTab = Browse;
	loadVisibleAvatars();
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
	topConsole = consoleInit(GFX_TOP, NULL);
	bottomConsole = consoleInit(GFX_BOTTOM, NULL);
	fsInit();
	amInit();
	httpcInit(0);
	mkdir("sdmc:/3ds/GH-App-Store", 0777);
	draw();

	while (aptMainLoop()) {
		hidScanInput();
		const u32 down = hidKeysDown();
		if (down & KEY_START) break;
		if (down & KEY_L) changeTab(-1);
		if (down & KEY_R) changeTab(1);
		if (down & KEY_TOUCH) {
			touchPosition touch;
			hidTouchRead(&touch);
			if (touch.py < 24) {
				activeTab = touch.px < 72 ? Browse : (touch.px < 144 ? Details : Downloads);
				draw();
			}
		}
		if (down & KEY_X) loadCatalog();
		if (activeTab == Browse) {
			const size_t oldPage = selectedApp / 10;
			if (down & KEY_RIGHT) {
				if (selectedApp + 1 < apps.size()) ++selectedApp;
				draw();
				if (selectedApp / 10 != oldPage) loadVisibleAvatars();
			}
			if (down & KEY_LEFT) {
				if (selectedApp > 0) --selectedApp;
				draw();
				if (selectedApp / 10 != oldPage) loadVisibleAvatars();
			}
			if (down & KEY_DOWN) {
				if (selectedApp + 5 < apps.size()) selectedApp += 5;
				draw();
				if (selectedApp / 10 != oldPage) loadVisibleAvatars();
			}
			if (down & KEY_UP) {
				if (selectedApp >= 5) selectedApp -= 5;
				draw();
				if (selectedApp / 10 != oldPage) loadVisibleAvatars();
			}
			if (down & KEY_A) {
				if (selectedApp < apps.size()) {
					selectedAsset = 0;
					activeTab = Details;
					draw();
				}
			}
			if (down & KEY_Y) installSelected(true);
		} else if (activeTab == Details) {
			if (down & KEY_DOWN) {
				if (selectedApp < apps.size() && selectedAsset + 1 < apps[selectedApp].assets.size())
					++selectedAsset;
				draw();
			}
			if (down & KEY_UP) {
				if (selectedAsset > 0) --selectedAsset;
				draw();
			}
			if (down & KEY_A) installSelected(false);
			if (down & KEY_Y) installSelected(true);
			if (down & KEY_B) { activeTab = Browse; draw(); }
		} else if (down & KEY_B) {
			activeTab = Browse;
			draw();
		}
		gspWaitForVBlank();
	}

	httpcExit();
	amExit();
	fsExit();
	gfxExit();
	return 0;
}
