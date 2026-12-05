// korys kool konsoles: the PSP app's mods (common/DESIGN.md, "Mods"), kept where PPSSPP itself loads them:
// - texture packs (a folder with textures.ini) -> PSP/TEXTURES/<game id>. PPSSPP loads one pack per game, so a
//   pack that is switched off waits next to it as "PSP/TEXTURES/<game id> - <name>.off" (PPSSPP ignores it).
// - cheat files (.ini, CWCheat) -> PSP/Cheats/<game id>.ini. Each dropped file is kept as its own block in that
//   file between "// korys mod: <name>" lines; a block that is switched off has its lines commented out, which
//   PPSSPP's own cheat reader and its Cheats screen (pause menu) both skip.
#pragma once

#include <string>
#include <vector>

#include "UI/KorysHome.h"

namespace Korys {
namespace Mods {

enum class Kind { TexturePack, Cheats };

struct Mod {
	std::string name;
	bool enabled = true;
	Kind kind = Kind::TexturePack;
};

// "ULUS-10041" / "ulus10041" -> "ULUS10041"
std::string NormalId(const std::string &id);
// A PSP game id by its looks: four letters and five digits.
bool IsGameId(const std::string &s);

// A folder that holds a PSP game itself (EBOOT.PBP or PSP_GAME), not a mod.
bool IsGameFolder(const std::string &path);

// The game a mod names by itself (a game id among its folder names, its textures.ini [games] list, or the _S line
// of a cheat file), or "" if it doesn't. Zips must be unpacked first.
std::string GameIdOf(const std::string &path);

// Unpacks a .zip into `into` (the Mac's own ditto, else unzip). Returns the mod's folder (a zip holding one folder:
// that folder), or "" on failure.
std::string Unpack(const std::string &zip, const std::string &into);

// Installs a mod (a folder or a .ini) for this game. `dropName` = the dropped file's name without its ending (the
// mod's name when its folders don't give a better one); `owned` = the path is the app's own unpacked copy (it may be
// moved rather than copied). Returns the status line, or an error that starts with '!'.
std::string Install(const std::string &path, const std::string &dropName, bool owned, const Recent &game);

std::vector<Mod> List(const Recent &game);
// "" when done, else an error to show.
std::string SetEnabled(const Recent &game, const Mod &mod, bool on);
// The folder "Show Mods in Finder" opens ("" when the game has no mods).
std::string Folder(const Recent &game);

}  // namespace Mods
}  // namespace Korys
