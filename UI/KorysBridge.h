// korys kool konsoles: what the PSP app's home screen (UI/KorysHome.cpp) shares with the Mac's own code
// (SDL/CocoaBarItems.mm) and with SDL's controller code. Plain C++ only, so Objective-C++ can include it.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace Korys {

// Runs fn on the interface thread at its next frame (from any thread: menus, controllers, mod installs).
void RunOnUI(std::function<void()> fn);
// Called every frame by the home and the game screens.
void UITick();

// A file dropped on the window; x/y where it was let go, in interface units (< 0: not known).
void Dropped(const std::string &path, float x, float y);
// A file is being dragged over the window (the Mac tells us; over = false when it leaves or is dropped).
void DragOver(bool over, float x, float y);

// Controllers (SDL/SDLJoystick.cpp): Player 1 got a controller or lost it. Any thread.
void PadEvent(int player, const std::string &name, bool connected);
// "Player 1: DualSense Wireless Controller" per connected player (the Controls menu).
std::vector<std::string> Players();

// The family's menu bar (common/DESIGN.md, "Menus"). SDL/CocoaBarItems.mm turns this table into the Mac's top
// menu bar; everything an item does is done here, with PPSSPP's own functions.
enum class Cmd {
	None, Separator,
	About, Settings, Hide, HideOthers, ShowAll, Quit,      // PSP (the app menu; Hide... are the Mac's own)
	OpenGame, ShowSaves,                                    // File
	Pause, Restart, SaveState, LoadState, BackToHome,       // Game (only while a game runs)
	Players, ControllerSettings,                            // Controls (Players = the "Player 1: ..." lines)
	Minimize, FullScreen,                                   // Window
};
enum MenuKeyMods { MOD_CMD = 1, MOD_CTRL = 2, MOD_ALT = 4 };
struct MenuItem {
	const char *title;
	const char *key;  // "" = none
	int mods;
	Cmd cmd;
};
struct Menu {
	const char *title;
	std::vector<MenuItem> items;
};
std::vector<Menu> MenuBar();
void MenuRun(Cmd cmd);
bool GameRunning();   // the Game menu works only then
// Once a frame from the main loop, with whether a controller's two small middle buttons are both held: a second of
// that puts the game away, like "Back to Home". KONSOLE_TEST_COMBO=<from>:<for> (seconds) holds them in tests.
void LeaveTick(bool held);
bool GamePaused();    // "Pause" reads "Resume"
void SetGameRunning(bool running);  // EmuScreen
// The Game menu's Pause / Save State / Load State for the game screen (EmuScreen::update takes them each frame).
enum class GameRequest { None, Pause, SaveState, LoadState };
GameRequest TakeGameRequest();
// The settings folder: Show Saves in Finder.
std::string SettingsFolder();
// Opens a folder in the Finder (the Mac) / the file manager.
void OpenFolder(const std::string &path);

// A small menu at the mouse (the tile's right-click menu): the Mac's own menu there, PPSSPP's popup elsewhere.
struct PopupItem {
	std::string title;
	bool enabled = true;
	bool checkable = false, checked = false;
	bool separator = false, header = false;
	std::function<void()> action;  // runs on the interface thread
};

#ifdef __APPLE__
// SDL/CocoaBarItems.mm
void ShowNativePopup(const std::vector<PopupItem> &items);
void OpenFolderMac(const std::string &path);
#endif

}  // namespace Korys
