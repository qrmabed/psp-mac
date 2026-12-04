// korys kool konsoles: the PSP app's home screen and play log (see common/DESIGN.md).
// The other apps draw this screen with Qt (common/qt-home/KonsoleHome.cpp); PPSSPP draws its own interface on the
// GPU, so the same screen is drawn here with PPSSPP's drawing tools: same layout, colours, timings and recent list.
#pragma once

#include <string>
#include <vector>

#include "Common/File/Path.h"
#include "Common/System/Request.h"
#include "Common/UI/View.h"

class ScreenManager;

namespace Korys {

// The play log: "[psp] text" on stdout (the launcher keeps and uploads it).
void Log(const std::string &line);
std::string Quote(const std::string &s);
// "scale=3x backend=Vulkan vsync=1 ...": the settings that matter for speed.
std::string Summary();

// Perf lines every 10 s while a game runs. Tick() is called every frame by the game screen.
void PerfStart(const std::string &title);
void PerfTick();
void PerfStop();

// A file dropped on the window or picked from a menu while the home screen shows.
void RequestPlay(const std::string &path);

struct Recent {
	std::string path, name, id;
	double played = 0;
};

class HomeView : public UI::View {
public:
	HomeView(ScreenManager *screenManager, RequesterToken token);
	~HomeView() override;

	void Draw(UIContext &dc) override;
	bool Touch(const TouchInput &input) override;
	void Update() override;
	std::string DescribeText() const override { return "PSP home"; }
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 640.0f;
		h = 480.0f;
	}

	void Play(const Path &path);

private:
	struct Tile {
		Recent game;
		bool exists = true;
		Bounds rect;
	};

	Bounds PanelRect() const;
	void Layout();
	void Refresh();
	void ShowStatus(const std::string &text, bool error, bool fade = true);
	void Remember(const Path &path, const std::string &name, const std::string &id);
	void PollPending(UIContext &dc);
	void DrawTileArt(UIContext &dc, const Bounds &r, float radius, const Path &path, float alpha, float glyphSize);

	ScreenManager *screenManager_;
	RequesterToken token_;
	std::vector<Tile> tiles_;
	int hoverTile_ = -1;
	bool hoverPanel_ = false;

	// a game being read before it starts
	Path pending_;
	double pendingSince_ = 0;
	bool busy_ = false;

	std::string status_;
	bool statusError_ = false;
	double statusSince_ = 0, statusUntil_ = 0;
	float statusAlpha_ = 0;

	bool launching_ = false;
	double launchStart_ = 0;
	Path launchPath_;
	std::string launchName_, launchId_;
};

}  // namespace Korys
