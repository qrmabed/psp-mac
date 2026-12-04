// korys kool konsoles: the PSP app's home screen and play log. Layout, colours and timings follow
// common/DESIGN.md and common/qt-home/KonsoleHome.cpp (the Qt apps' copy of this screen).

#include "UI/KorysHome.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#include "Common/Data/Format/JSONReader.h"
#include "Common/File/FileUtil.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/Render/Text/Font.h"
#include "Common/System/Display.h"
#include "Common/System/System.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Context.h"
#include "Common/UI/Screen.h"
#include "Core/Config.h"
#include "Core/ConfigValues.h"
#include "Core/HW/Display.h"
#include "Core/Loaders.h"
#include "UI/EmuScreen.h"
#include "UI/GameInfoCache.h"

namespace Korys {

// ---- theme (DESIGN.md: PSP) ------------------------------------------------------------------------------------------

namespace {
constexpr uint32_t kInk = 0x07080A, kPanel = 0x14161B, kAccent = 0x4C8DFF, kAccent2 = 0xBFD4FF;
constexpr uint32_t kText = 0xF2F4F7, kDim = 0x8A8F9C, kAlert = 0xFF5A5F;
constexpr int kMaxRecent = 12;
const char *const kExtensions[] = {"iso", "cso", "chd", "pbp", "elf", "prx"};
const char *const kHint = ".iso / .cso / .chd / .pbp";

// 0xRRGGBB + alpha -> PPSSPP's vertex colour (0xAABBGGRR)
uint32_t Col(uint32_t rgb, float a = 1.0f) {
	const uint32_t A = (uint32_t)(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
	return (A << 24) | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

struct P {
	float x, y;
};

// A rounded rectangle's outline, clockwise (y down), `seg` points per corner.
std::vector<P> RoundRect(float x, float y, float w, float h, float r, int seg = 12) {
	r = std::max(0.0f, std::min(r, std::min(w, h) / 2));
	std::vector<P> pts;
	pts.reserve(size_t(4 * (seg + 1)));
	const float cx[4] = {x + w - r, x + w - r, x + r, x + r};
	const float cy[4] = {y + r, y + h - r, y + h - r, y + r};
	for (int c = 0; c < 4; c++) {
		const float a0 = float(-M_PI / 2 + c * M_PI / 2);
		for (int i = 0; i <= seg; i++) {
			const float a = a0 + float(M_PI / 2) * i / seg;
			pts.push_back({cx[c] + r * cosf(a), cy[c] + r * sinf(a)});
		}
	}
	return pts;
}

P Normal(const std::vector<P> &pts, size_t i) {
	const P &a = pts[(i + pts.size() - 1) % pts.size()], &b = pts[(i + 1) % pts.size()];
	float dx = b.x - a.x, dy = b.y - a.y;
	const float l = std::max(1e-5f, sqrtf(dx * dx + dy * dy));
	return {dy / l, -dx / l};  // outward for a clockwise outline (y down)
}

// Filled convex shape with a soft one-pixel edge (the UI has no anti-aliasing of its own).
void Fill(DrawBuffer &db, const std::vector<P> &pts, uint32_t color) {
	if (pts.size() < 3)
		return;
	float cx = 0, cy = 0;
	for (const P &p : pts) {
		cx += p.x;
		cy += p.y;
	}
	cx /= pts.size();
	cy /= pts.size();
	const float f = g_display.pixel_in_dps_x;
	const uint32_t clear = color & 0x00FFFFFF;
	for (size_t i = 0; i < pts.size(); i++) {
		const P &a = pts[i], &b = pts[(i + 1) % pts.size()];
		db.V(cx, cy, color, 0, 0);
		db.V(a.x, a.y, color, 0, 0);
		db.V(b.x, b.y, color, 0, 0);
		const P na = Normal(pts, i), nb = Normal(pts, (i + 1) % pts.size());
		db.V(a.x, a.y, color, 0, 0);
		db.V(b.x, b.y, color, 0, 0);
		db.V(b.x + nb.x * f, b.y + nb.y * f, clear, 0, 0);
		db.V(a.x, a.y, color, 0, 0);
		db.V(b.x + nb.x * f, b.y + nb.y * f, clear, 0, 0);
		db.V(a.x + na.x * f, a.y + na.y * f, clear, 0, 0);
	}
}

// A band between a shape grown by o1 and by o2, coloured c1 -> c2 (the launch glow).
void Band(DrawBuffer &db, float x, float y, float w, float h, float r, float o1, float o2, uint32_t c1, uint32_t c2) {
	const std::vector<P> in = RoundRect(x - o1, y - o1, w + 2 * o1, h + 2 * o1, r + o1);
	const std::vector<P> out = RoundRect(x - o2, y - o2, w + 2 * o2, h + 2 * o2, r + o2);
	for (size_t i = 0; i < in.size(); i++) {
		const size_t j = (i + 1) % in.size();
		db.V(in[i].x, in[i].y, c1, 0, 0);
		db.V(in[j].x, in[j].y, c1, 0, 0);
		db.V(out[j].x, out[j].y, c2, 0, 0);
		db.V(in[i].x, in[i].y, c1, 0, 0);
		db.V(out[j].x, out[j].y, c2, 0, 0);
		db.V(out[i].x, out[i].y, c2, 0, 0);
	}
}

void Segment(DrawBuffer &db, P a, P b, float hw, uint32_t color) {
	float dx = b.x - a.x, dy = b.y - a.y;
	const float l = sqrtf(dx * dx + dy * dy);
	if (l < 1e-4f)
		return;
	const float nx = -dy / l * hw, ny = dx / l * hw;
	db.V(a.x + nx, a.y + ny, color, 0, 0);
	db.V(b.x + nx, b.y + ny, color, 0, 0);
	db.V(b.x - nx, b.y - ny, color, 0, 0);
	db.V(a.x + nx, a.y + ny, color, 0, 0);
	db.V(b.x - nx, b.y - ny, color, 0, 0);
	db.V(a.x - nx, a.y - ny, color, 0, 0);
}

// A line along points, round joins and caps.
void Stroke(DrawBuffer &db, const std::vector<P> &pts, float width, uint32_t color, bool closed) {
	const size_t n = pts.size();
	for (size_t i = 0; i + (closed ? 0 : 1) < n; i++)
		Segment(db, pts[i], pts[(i + 1) % n], width / 2, color);
	for (const P &p : pts)
		db.FillCircle(p.x, p.y, width / 2, 10, color);
}

// The drop panel's dashed outline: 10 on, 8 off, 2 wide.
void Dashed(DrawBuffer &db, const std::vector<P> &pts, float width, uint32_t color) {
	const float on = 10, off = 8;
	float phase = 0;
	bool drawing = true;
	for (size_t i = 0; i < pts.size(); i++) {
		P a = pts[i];
		const P b = pts[(i + 1) % pts.size()];
		float dx = b.x - a.x, dy = b.y - a.y;
		float len = sqrtf(dx * dx + dy * dy);
		while (len > 1e-4f) {
			const float left = (drawing ? on : off) - phase;
			const float step = std::min(left, len);
			const P c = {a.x + dx / len * step, a.y + dy / len * step};
			if (drawing)
				Segment(db, a, c, width / 2, color);
			phase += step;
			if (phase >= (drawing ? on : off) - 1e-4f) {
				phase = 0;
				drawing = !drawing;
			}
			dx = b.x - c.x;
			dy = b.y - c.y;
			len = sqrtf(dx * dx + dy * dy);
			a = c;
		}
	}
}

// The PSP glyph: the console's wide body and its screen's wave (KonsoleHome.cpp, Glyph::Wide).
void Glyph(DrawBuffer &db, float cxp, float cyp, float s, float alpha) {
	const float w = s * 0.12f, h = s * 0.56f;
	const float bx = cxp - s / 2 + w / 2, by = cyp - h / 2, bw = s - w;
	Stroke(db, RoundRect(bx, by, bw, h, h / 2, 14), w, Col(kAccent, alpha), true);
	const float x0 = bx + h * 0.42f, x1 = bx + bw - h * 0.42f;
	const P p0 = {x0, cyp + h * 0.06f}, p1 = {x0 + (x1 - x0) * 0.35f, cyp - h * 0.28f};
	const P p2 = {x0 + (x1 - x0) * 0.65f, cyp + h * 0.30f}, p3 = {x1, cyp - h * 0.06f};
	std::vector<P> wave;
	for (int i = 0; i <= 24; i++) {
		const float t = i / 24.0f, u = 1 - t;
		wave.push_back({u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x,
		                u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y});
	}
	Stroke(db, wave, w * 0.7f, Col(kAccent2, alpha), false);
}

float EaseOutBack(float t) {
	const float c1 = 1.70158f, c3 = c1 + 1;
	return 1 + c3 * powf(t - 1, 3) + c1 * powf(t - 1, 2);
}

FontStyle Font(int px, bool bold = false) {
	return FontStyle(FontFamily::SansSerif, px, bold ? FontStyleFlags::Bold : FontStyleFlags::Default);
}

Path HomeDir() {
	return g_Config.memStickDirectory / "home";
}

std::string JsonEscape(const std::string &s) {
	std::string o;
	for (char c : s) {
		if (c == '"' || c == '\\') {
			o += '\\';
			o += c;
		} else if ((unsigned char)c < 0x20) {
			char buf[8];
			snprintf(buf, sizeof(buf), "\\u%04x", c);
			o += buf;
		} else {
			o += c;
		}
	}
	return o;
}

std::vector<Recent> LoadRecent() {
	std::vector<Recent> out;
	std::string data;
	if (!File::ReadTextFileToString(HomeDir() / "recent.json", &data))
		return out;
	json::JsonReader reader(data.c_str(), data.size());
	if (!reader.ok())
		return out;
	const JsonValue list = reader.rootArray();
	if (list.getTag() != JSON_ARRAY)
		return out;
	for (const auto node : list) {
		json::JsonGet o = node->value;
		Recent r;
		r.path = o.getStringOr("path", "");
		r.name = o.getStringOr("name", "");
		r.id = o.getStringOr("id", "");
		r.played = o.getFloat("played", 0);
		if (!r.path.empty())
			out.push_back(r);
	}
	return out;
}

void SaveRecent(const std::vector<Recent> &list) {
	File::CreateFullPath(HomeDir());
	std::string s = "[\n";
	for (size_t i = 0; i < list.size(); i++) {
		char played[32];
		snprintf(played, sizeof(played), "%.0f", list[i].played);
		s += "    {\n        \"id\": \"" + JsonEscape(list[i].id) + "\",\n        \"name\": \"" + JsonEscape(list[i].name) +
		     "\",\n        \"path\": \"" + JsonEscape(list[i].path) + "\",\n        \"played\": " + played + "\n    }" +
		     (i + 1 < list.size() ? ",\n" : "\n");
	}
	s += "]\n";
	const Path tmp = HomeDir() / "recent.json.tmp";
	if (File::WriteStringToFile(true, s, tmp))
		File::Rename(tmp, HomeDir() / "recent.json");
}

bool Inside(const Bounds &b, float x, float y) {
	return x >= b.x && x < b.x2() && y >= b.y && y < b.y2();
}

std::string Lower(std::string s) {
	for (char &c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}

HomeView *s_home = nullptr;
// Test aid: KONSOLE_TEST_PLAY=<file> acts as a drop 6 seconds after the app opens (once). Kept outside the view:
// PPSSPP rebuilds its views (start-up, resizes), which would lose it.
std::string s_testPath;
double s_testAt = 0;
}  // namespace

// ---- play log --------------------------------------------------------------------------------------------------------

void Log(const std::string &line) {
	static std::mutex m;
	std::lock_guard<std::mutex> guard(m);
	fprintf(stdout, "[psp] %s\n", line.c_str());
	fflush(stdout);
}

std::string Quote(const std::string &s) {
	std::string o = "\"";
	for (char c : s)
		o += (c == '"') ? '\'' : c;
	return o + "\"";
}

std::string Summary() {
	char buf[160];
	snprintf(buf, sizeof(buf), "scale=%dx backend=%s vsync=%d frameskip=%d", g_Config.iInternalResolution,
	         GPUBackendToString((GPUBackend)g_Config.iGPUBackend).c_str(), g_Config.bVSync ? 1 : 0, g_Config.iFrameSkip);
	return buf;
}

static int Heat() {
#ifdef __APPLE__
	using Get = id (*)(id, SEL);
	using Msg = long (*)(id, SEL);
	id info = reinterpret_cast<Get>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSProcessInfo")),
	                                              sel_registerName("processInfo"));
	return info ? int(reinterpret_cast<Msg>(objc_msgSend)(info, sel_registerName("thermalState"))) : -1;
#else
	return -1;
#endif
}

namespace {
struct PerfState {
	bool running = false;
	std::string title;
	double start = 0, lastSample = 0, lastLog = 0;
	std::vector<double> window;
} s_perf;
}  // namespace

void PerfStart(const std::string &title) {
	PerfStop();
	s_perf.running = true;
	s_perf.title = title;
	s_perf.start = s_perf.lastSample = s_perf.lastLog = time_now_d();
	s_perf.window.clear();
}

void PerfTick() {
	if (!s_perf.running)
		return;
	const double now = time_now_d();
	if (now - s_perf.lastSample < 1.0)
		return;
	s_perf.lastSample = now;
	float vps = 0, fps = 0, actual = 0;
	__DisplayGetFPS(&vps, &fps, &actual);
	s_perf.window.push_back(fps);
	if (now - s_perf.lastLog >= 10.0 && !s_perf.window.empty()) {
		s_perf.lastLog = now;
		double sum = 0, lo = 1e9, hi = 0;
		for (double v : s_perf.window) {
			sum += v;
			lo = std::min(lo, v);
			hi = std::max(hi, v);
		}
		char buf[256];
		snprintf(buf, sizeof(buf), "perf t=%d fps=%.1f min=%.1f max=%.1f heat=%d %s", int(now - s_perf.start + 0.5),
		         sum / s_perf.window.size(), lo, hi, Heat(), Summary().c_str());
		Log(buf);
		s_perf.window.clear();
	}
}

void PerfStop() {
	if (!s_perf.running)
		return;
	s_perf.running = false;
	char buf[64];
	snprintf(buf, sizeof(buf), " played_s=%d", int(time_now_d() - s_perf.start + 0.5));
	Log("stop title=" + Quote(s_perf.title) + buf);
}

void RequestPlay(const std::string &path) {
	if (s_home)
		s_home->Play(Path(path));
	else
		System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, path);
}

// ---- the home screen -------------------------------------------------------------------------------------------------

HomeView::HomeView(ScreenManager *screenManager, RequesterToken token)
	: UI::View(new UI::LinearLayoutParams(UI::FILL_PARENT, UI::FILL_PARENT, 1.0f)), screenManager_(screenManager),
	  token_(token) {
	s_home = this;
	Refresh();
	static bool tested = false;
	if (const char *test = getenv("KONSOLE_TEST_PLAY"); test && *test && !tested) {
		tested = true;
		s_testPath = test;
		s_testAt = time_now_d() + 6.0;
	}
}

HomeView::~HomeView() {
	if (s_home == this)
		s_home = nullptr;
}

void HomeView::Refresh() {
	tiles_.clear();
	for (const Recent &r : LoadRecent()) {
		Tile t;
		t.game = r;
		t.exists = File::Exists(Path(r.path));
		tiles_.push_back(t);
	}
}

Bounds HomeView::PanelRect() const {
	const float W = bounds_.w, H = bounds_.h;
	const float w = std::min(760.0f, W - 96), h = 300;
	const int perRow = std::max(1, int((std::min(1100.0f, W - 48) + 24) / (132 + 24)));
	const int rows = tiles_.empty() ? 0 : int((tiles_.size() + perRow - 1) / perRow);
	const float recentH = rows ? 36 + 18 + 14 + rows * (132 + 8 + 18 + 24) : 0;
	const float top = std::max(32.0f, (H - (h + 48 + recentH)) / 2);
	return Bounds(bounds_.x + (W - w) / 2, bounds_.y + top, w, h);
}

void HomeView::Layout() {
	const Bounds panel = PanelRect();
	const float rowW = std::min(1100.0f, bounds_.w - 48);
	const int perRow = std::max(1, int((rowW + 24) / (132 + 24)));
	float y = panel.y2() + 48 + 36 + 18 + 14;
	for (size_t i = 0; i < tiles_.size(); i += size_t(perRow)) {
		const size_t n = std::min(tiles_.size() - i, size_t(perRow));
		const float lineW = n * 132.0f + (n - 1) * 24.0f;
		float x = bounds_.x + (bounds_.w - lineW) / 2;
		for (size_t k = 0; k < n; k++, x += 132 + 24)
			tiles_[i + k].rect = Bounds(x, y, 132, 132);
		y += 132 + 8 + 18 + 24;
	}
}

void HomeView::ShowStatus(const std::string &text, bool error, bool fade) {
	status_ = text;
	statusError_ = error;
	statusSince_ = time_now_d();
	statusUntil_ = fade ? statusSince_ + 6.0 : 1e18;
}

void HomeView::Play(const Path &path) {
	if (launching_ || busy_)
		return;
	const std::string file = path.GetFilename();
	const std::string ext = Lower(path.GetFileExtension());  // ".iso"
	bool known = false;
	for (const char *e : kExtensions)
		known = known || ext == std::string(".") + e;
	if (!known && !File::IsDirectory(path)) {
		Log("rejected file=" + Quote(file) + " why=type");
		ShowStatus("“" + file + "” isn't a PSP game. PSP games end in " + kHint + ".", true);
		return;
	}
	pending_ = path;
	pendingSince_ = time_now_d();
	busy_ = true;
}

void HomeView::Remember(const Path &path, const std::string &name, const std::string &id) {
	std::vector<Recent> list = LoadRecent();
	const std::string key = path.ToString();
	list.erase(std::remove_if(list.begin(), list.end(), [&](const Recent &r) { return r.path == key; }), list.end());
	list.insert(list.begin(), Recent{key, name, id, (double)time(nullptr)});
	if ((int)list.size() > kMaxRecent)
		list.resize(kMaxRecent);
	SaveRecent(list);
}

// The game's own details come from PPSSPP's game info cache (read in the background).
void HomeView::PollPending(UIContext &dc) {
	if (!s_testPath.empty() && time_now_d() >= s_testAt) {
		const std::string test = s_testPath;
		s_testPath.clear();
		Play(Path(test));
	}
	if (pending_.empty() || time_now_d() < pendingSince_)
		return;
	busy_ = true;
	std::shared_ptr<GameInfo> info =
		g_gameInfoCache->GetInfo(dc.GetDrawContext(), pending_, GameInfoFlags::PARAM_SFO | GameInfoFlags::ICON);
	if (!info->Ready(GameInfoFlags::PARAM_SFO))
		return;
	const std::string file = pending_.GetFilename();
	const IdentifiedFileType type = info->fileType;
	std::string why;
	switch (type) {
	case IdentifiedFileType::PSP_PBP_DIRECTORY:
	case IdentifiedFileType::PSP_PBP:
	case IdentifiedFileType::PSP_ELF:
	case IdentifiedFileType::PSP_ISO:
	case IdentifiedFileType::PSP_ISO_NP:
	case IdentifiedFileType::PSP_DISC_DIRECTORY:
		break;
	case IdentifiedFileType::PSP_PS1_PBP:
	case IdentifiedFileType::PSX_ISO:
		why = "“" + file + "” is a PlayStation 1 game: the PSP app plays PSP games.";
		break;
	case IdentifiedFileType::PS2_ISO:
		why = "“" + file + "” is a PS2 game. Open it with the PS2 app.";
		break;
	case IdentifiedFileType::PSP_UMD_VIDEO_ISO:
		why = "“" + file + "” is a UMD movie, not a game.";
		break;
	default:
		why = "“" + file + "” isn't a PSP game, or it's damaged.";
		break;
	}
	if (!why.empty()) {
		Log("rejected file=" + Quote(file) + " why=" + Quote(why));
		ShowStatus(why, true);
		pending_.clear();
		busy_ = false;
		return;
	}
	// give the icon a moment to arrive, so the launch shows the game's own picture
	if (!info->Ready(GameInfoFlags::ICON) && time_now_d() - pendingSince_ < 1.5)
		return;

	std::string name = info->GetTitle();
	if (name.empty() || name == file) {  // no name of its own: the file's name without its ending
		name = file;
		const size_t dot = name.rfind('.');
		if (dot != std::string::npos && dot > 0)
			name.resize(dot);
	}
	const std::string id = info->id;
	Remember(pending_, name, id);
	launchPath_ = pending_;
	launchName_ = name;
	launchId_ = id;
	pending_.clear();
	busy_ = false;
	status_.clear();
	statusUntil_ = 0;
	launching_ = true;
	launchStart_ = time_now_d();
}

void HomeView::Update() {
	UI::View::Update();
	if (launching_ && time_now_d() - launchStart_ >= 1.4) {
		launching_ = false;
		Log("play title=" + Quote(launchName_) + " id=" + launchId_ + " file=" + Quote(launchPath_.GetFilename()) + " " +
		    Summary());
		PerfStart(launchName_);
		screenManager_->switchScreen(new EmuScreen(launchPath_));
	}
}

bool HomeView::Touch(const TouchInput &input) {
	if (launching_)
		return true;
	if (input.flags & TouchInputFlags::MOVE) {
		hoverPanel_ = Inside(PanelRect(), input.x, input.y);
		hoverTile_ = -1;
		for (size_t i = 0; i < tiles_.size(); i++)
			if (Inside(tiles_[i].rect, input.x, input.y))
				hoverTile_ = int(i);
	}
	if (input.flags & TouchInputFlags::UP) {
		if (Inside(PanelRect(), input.x, input.y)) {
			System_BrowseForFile(token_, "Pick a PSP game", BrowseFileType::BOOTABLE,
			                     [](const std::string &value, int) { RequestPlay(value); });
		} else {
			for (const Tile &t : tiles_) {
				if (!Inside(t.rect, input.x, input.y))
					continue;
				if (t.exists)
					Play(Path(t.game.path));
				else
					ShowStatus("Can't find “" + t.game.name + "” where it used to be. Drop it here again.", true);
			}
		}
	}
	return true;
}

// The game's own picture (PSP icons are 144x80: shown whole, centred) in a rounded panel-coloured box.
void HomeView::DrawTileArt(UIContext &dc, const Bounds &r, float radius, const Path &path, float alpha,
                           float glyphSize) {
	dc.Flush();
	dc.BeginNoTex();
	Fill(*dc.Draw(), RoundRect(r.x, r.y, r.w, r.h, radius), Col(kPanel, alpha));
	std::shared_ptr<GameInfo> info =
		g_gameInfoCache->GetInfo(dc.GetDrawContext(), path, GameInfoFlags::PARAM_SFO | GameInfoFlags::ICON);
	Draw::Texture *tex = info->icon.texture;
	if (!tex) {
		Glyph(*dc.Draw(), r.centerX(), r.centerY(), glyphSize, alpha);
		dc.Flush();
		dc.Begin();
		return;
	}
	dc.Flush();
	dc.Begin();
	const float tw = (float)tex->Width(), th = (float)tex->Height();
	const float inset = (tw / th > 0.85f && tw / th < 1.18f) ? radius * 0.3f : 0.0f;
	const float bw = r.w - 2 * inset, bh = r.h - 2 * inset;
	float w = bw, h = bw * th / tw;
	if (h > bh) {
		h = bh;
		w = bh * tw / th;
	}
	dc.GetDrawContext()->BindTexture(0, tex);
	dc.Draw()->DrawTexRect(r.centerX() - w / 2, r.centerY() - h / 2, r.centerX() + w / 2, r.centerY() + h / 2, 0, 0, 1,
	                       1, Col(0xFFFFFF, alpha));
	dc.Flush();
	dc.RebindTexture();
}

void HomeView::Draw(UIContext &dc) {
	PollPending(dc);
	Layout();
	const double now = time_now_d();
	DrawBuffer &db = *dc.Draw();

	dc.Flush();
	dc.BeginNoTex();
	db.Rect(bounds_.x, bounds_.y, bounds_.w, bounds_.h, Col(kInk));

	// the drop panel
	const Bounds panel = PanelRect();
	Fill(db, RoundRect(panel.x, panel.y, panel.w, panel.h, 28), Col(kPanel));
	Dashed(db, RoundRect(panel.x + 6, panel.y + 6, panel.w - 12, panel.h - 12, 22, 16), 2,
	       Col(hoverPanel_ ? kAccent : kDim));

	// glyph, title, hint (one centred block)
	const std::string title = busy_ ? "One moment…" : "Drop a PSP game here";
	const std::string hint = std::string(kHint) + "  ·  or click to pick one";
	float tw, th, hw, hh;
	dc.MeasureText(Font(34, true), 1.0f, 1.0f, title, &tw, &th);
	dc.MeasureText(Font(16), 1.0f, 1.0f, hint, &hw, &hh);
	float y = panel.centerY() - (64 + 18 + th + 8 + hh) / 2;
	Glyph(db, panel.centerX(), y + 32, 64, 1.0f);
	dc.Flush();
	dc.Begin();
	y += 64 + 18;
	dc.SetFontStyle(Font(34, true));
	dc.DrawTextRect(title, Bounds(panel.x + 24, y, panel.w - 48, th), Col(kText), ALIGN_HCENTER | ALIGN_TOP);
	y += th + 8;
	dc.SetFontStyle(Font(16));
	dc.DrawTextRect(hint, Bounds(panel.x + 24, y, panel.w - 48, hh), Col(kDim), ALIGN_HCENTER | ALIGN_TOP);

	// the status line (fades in and out in 250 ms; gone 6 s after it appears)
	const float target = (!status_.empty() && now < statusUntil_) ? 1.0f : 0.0f;
	statusAlpha_ += std::clamp(target - statusAlpha_, -1.0f / 15, 1.0f / 15);
	if (statusAlpha_ > 0.001f && !status_.empty()) {
		const float w = std::min(700.0f, bounds_.w - 48);
		dc.SetFontStyle(Font(16));
		dc.DrawTextRect(status_, Bounds(bounds_.x + (bounds_.w - w) / 2, panel.y2() + 16, w, 44),
		                Col(statusError_ ? kAlert : kAccent, statusAlpha_), ALIGN_HCENTER | ALIGN_TOP | FLAG_WRAP_TEXT);
	}

	// played recently
	if (!tiles_.empty()) {
		dc.SetFontStyle(Font(13, true));
		dc.DrawTextRect("PLAYED RECENTLY", Bounds(bounds_.x, panel.y2() + 48 + 36, bounds_.w, 18), Col(kDim),
		                ALIGN_HCENTER | ALIGN_TOP);
		for (size_t i = 0; i < tiles_.size(); i++) {
			const Tile &t = tiles_[i];
			const float sc = (int(i) == hoverTile_ && t.exists) ? 1.05f : 1.0f;
			const Bounds r(t.rect.centerX() - 66 * sc, t.rect.centerY() - 66 * sc, 132 * sc, 132 * sc);
			const float a = t.exists ? 1.0f : 0.35f;
			DrawTileArt(dc, r, 16, Path(t.game.path), a, 56);
			dc.SetFontStyle(Font(13));
			dc.DrawTextRect(t.game.name, Bounds(t.rect.x, t.rect.y2() + 8, 132, 18), Col(kText, a),
			                ALIGN_HCENTER | ALIGN_TOP | FLAG_ELLIPSIZE_TEXT);
		}
	}

	// the launch layer: fade 300 ms, the art pops 0.6 -> 1 in 450 ms (out-back), the game starts at 1.4 s
	if (launching_) {
		const float t = float(now - launchStart_);
		const float la = std::clamp(t / 0.3f, 0.0f, 1.0f);
		const float pop = 0.6f + 0.4f * EaseOutBack(std::clamp(t / 0.45f, 0.0f, 1.0f));
		dc.Flush();
		dc.BeginNoTex();
		db.Rect(bounds_.x, bounds_.y, bounds_.w, bounds_.h, Col(kInk, la));
		float nw, nh;
		dc.MeasureText(Font(30, true), 1.0f, 1.0f, launchName_, &nw, &nh);
		const float blockH = 300 + 26 + nh;
		const float cx = bounds_.centerX(), cy = bounds_.y + (bounds_.h - blockH) / 2 + 150;
		const float side = 300 * pop;
		const float ax = cx - side / 2, ay = cy - side / 2;
		// the glow (accent, 50 %, soft over ~60 px, scaled with the pop)
		const float steps[] = {0, 6, 14, 24, 36, 50, 66};
		const float alphas[] = {0.5f, 0.42f, 0.28f, 0.16f, 0.08f, 0.03f, 0.0f};
		for (int k = 0; k + 1 < 7; k++)
			Band(db, ax, ay, side, side, 26 * pop, steps[k] * pop, steps[k + 1] * pop, Col(kAccent, alphas[k] * la),
			     Col(kAccent, alphas[k + 1] * la));
		dc.Flush();
		dc.Begin();
		DrawTileArt(dc, Bounds(ax, ay, side, side), 26 * pop, launchPath_, la, side * 0.6f);
		const float w = std::min(700.0f, bounds_.w - 48);
		dc.SetFontStyle(Font(30, true));
		dc.DrawTextRect(launchName_, Bounds(cx - w / 2, bounds_.y + (bounds_.h - blockH) / 2 + 300 + 26, w, nh * 2),
		                Col(kText, la), ALIGN_HCENTER | ALIGN_TOP | FLAG_WRAP_TEXT);
	}
	dc.Flush();
	dc.Begin();
}

}  // namespace Korys
