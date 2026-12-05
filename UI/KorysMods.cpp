// korys kool konsoles: the PSP app's mods. See KorysMods.h and common/DESIGN.md ("Mods").

#include "UI/KorysMods.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/File/Path.h"
#include "Core/Config.h"
#include "Core/System.h"
#include "Core/Util/PathUtil.h"

extern char **environ;

namespace Korys {
namespace Mods {

namespace {
const char *const kMarker = ".korys-mod";            // a texture pack's name, inside its folder
const char *const kBlockStart = "// korys mod: ";    // a cheat file's block in <id>.ini
const char *const kBlockEnd = "// korys mod end: ";
const char *const kOff = "//off ";                    // a line of a cheat block that is switched off

std::string Lower(std::string s) {
	for (char &c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}

std::string Trim(const std::string &s) {
	size_t a = 0, b = s.size();
	while (a < b && isspace((unsigned char)s[a]))
		a++;
	while (b > a && isspace((unsigned char)s[b - 1]))
		b--;
	return s.substr(a, b - a);
}

bool StartsWith(const std::string &s, const std::string &p) {
	return s.compare(0, p.size(), p) == 0;
}

std::vector<File::FileInfo> Entries(const Path &dir) {
	std::vector<File::FileInfo> files;
	File::GetFilesInDir(dir, &files, nullptr, File::GETFILES_GETHIDDEN);
	files.erase(std::remove_if(files.begin(), files.end(),
	                           [](const File::FileInfo &f) { return f.name == "__MACOSX" || f.name == ".DS_Store"; }),
	            files.end());
	return files;
}

bool HasFile(const Path &dir, const char *name) {
	for (const File::FileInfo &f : Entries(dir))
		if (!f.isDirectory && Lower(f.name) == name)
			return true;
	return false;
}

bool IsPackRoot(const Path &dir) {
	return HasFile(dir, "textures.ini") || HasFile(dir, "textures.zip");
}

// The folder of a texture pack inside a dropped folder (it may be the folder itself or a few levels down, the way
// packs are often zipped: "Pack/PSP/TEXTURES/ULUS10041/textures.ini"). Empty if there's none.
Path FindPackRoot(const Path &root) {
	std::deque<std::pair<Path, int>> todo{{root, 0}};
	while (!todo.empty()) {
		auto [dir, depth] = todo.front();
		todo.pop_front();
		if (IsPackRoot(dir))
			return dir;
		if (depth >= 4)
			continue;
		for (const File::FileInfo &f : Entries(dir))
			if (f.isDirectory)
				todo.push_back({f.fullName, depth + 1});
	}
	return Path();
}

// A cheat file in a dropped folder (the first .ini that isn't a texture pack's).
Path FindCheatFile(const Path &root, int depth = 0) {
	std::vector<File::FileInfo> files = Entries(root);
	for (const File::FileInfo &f : files)
		if (!f.isDirectory && Path(f.name).GetFileExtension() == ".ini" && Lower(f.name) != "textures.ini")
			return f.fullName;
	if (depth < 3)
		for (const File::FileInfo &f : files)
			if (f.isDirectory) {
				Path p = FindCheatFile(f.fullName, depth + 1);
				if (!p.empty())
					return p;
			}
	return Path();
}

std::vector<std::string> Lines(const std::string &text) {
	std::vector<std::string> out;
	size_t start = 0;
	while (start <= text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		out.push_back(line);
		start = end + 1;
	}
	while (!out.empty() && out.back().empty())
		out.pop_back();
	if (!out.empty() && StartsWith(out[0], "\xEF\xBB\xBF"))
		out[0] = out[0].substr(3);
	return out;
}

std::string Join(const std::vector<std::string> &lines) {
	std::string s;
	for (const std::string &l : lines)
		s += l + "\n";
	return s;
}

bool CopyDir(const Path &from, const Path &to) {
	if (!File::CreateFullPath(to))
		return false;
	for (const File::FileInfo &f : Entries(from)) {
		if (f.isDirectory) {
			if (!CopyDir(f.fullName, to / f.name))
				return false;
		} else if (!File::Copy(f.fullName, to / f.name)) {
			return false;
		}
	}
	return true;
}

// Folder-safe mod name
std::string Safe(std::string s) {
	for (char &c : s)
		if (c == '/' || c == '\\' || c == ':')
			c = '-';
	s = Trim(s);
	return s.empty() ? std::string("Mod") : s;
}

bool Generic(const std::string &name) {
	const std::string l = Lower(Trim(name));
	return l.empty() || IsGameId(name) || l == "psp" || l == "textures" || l == "cheats" || l == "cheat" ||
	       l == "memstick" || l == "texture pack" || l == "mod" || l == "mods";
}

Path TexDir() { return GetSysDirectory(DIRECTORY_TEXTURES); }
Path CheatFile(const Recent &game) { return GetSysDirectory(DIRECTORY_CHEATS) / (game.id + ".ini"); }
Path OnPack(const Recent &game) { return TexDir() / game.id; }
Path OffPack(const Recent &game, const std::string &name) { return TexDir() / (game.id + " - " + Safe(name) + ".off"); }

// The name of the texture pack in this folder ("Texture pack" when it was put there by hand).
std::string PackName(const Path &dir, const std::string &fallback = "Texture pack") {
	std::string name;
	if (File::ReadTextFileToString(dir / kMarker, &name) && !Trim(name).empty())
		return Trim(name);
	return fallback;
}

// The cheat lines of a CWCheat file meant for this game: other games' sections and the _S/_G header lines left out.
std::vector<std::string> CheatsFor(const std::vector<std::string> &lines, const std::string &id) {
	int sections = 0;
	for (const std::string &l : lines)
		if (StartsWith(Trim(l), "_S"))
			sections++;
	std::vector<std::string> out;
	bool keep = true;
	for (const std::string &raw : lines) {
		const std::string l = Trim(raw);
		if (StartsWith(l, "_S")) {
			keep = sections <= 1 || NormalId(l.substr(2)) == NormalId(id);
			continue;
		}
		if (StartsWith(l, "_G") || l.empty() || !keep)
			continue;
		out.push_back(l);
	}
	return out;
}

bool HasCheats(const std::vector<std::string> &lines) {
	for (const std::string &l : lines)
		if (StartsWith(l, "_C"))
			return true;
	return false;
}

// [begin, end] of the named block in the game's cheat file, or {-1, -1}
std::pair<int, int> FindBlock(const std::vector<std::string> &lines, const std::string &name) {
	for (size_t i = 0; i < lines.size(); i++) {
		if (lines[i] != kBlockStart + name)
			continue;
		for (size_t j = i + 1; j < lines.size(); j++)
			if (lines[j] == kBlockEnd + name)
				return {(int)i, (int)j};
	}
	return {-1, -1};
}

int Run(const std::vector<std::string> &args) {
	std::vector<char *> argv;
	for (const std::string &a : args)
		argv.push_back(const_cast<char *>(a.c_str()));
	argv.push_back(nullptr);
	pid_t pid = 0;
	if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
		return -1;
	int status = 0;
	if (waitpid(pid, &status, 0) < 0)
		return -1;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
}  // namespace

std::string NormalId(const std::string &id) {
	std::string out;
	for (char c : id)
		if (c != '-' && c != '_' && !isspace((unsigned char)c))
			out += (char)toupper((unsigned char)c);
	return out;
}

bool IsGameId(const std::string &s) {
	const std::string n = NormalId(s);
	if (n.size() != 9)
		return false;
	for (int i = 0; i < 4; i++)
		if (!isalpha((unsigned char)n[i]))
			return false;
	for (int i = 4; i < 9; i++)
		if (!isdigit((unsigned char)n[i]))
			return false;
	return true;
}

bool IsGameFolder(const std::string &path) {
	const Path p(path);
	if (!File::IsDirectory(p))
		return false;
	return File::Exists(p / "EBOOT.PBP") || File::IsDirectory(p / "PSP_GAME");
}

std::string GameIdOf(const std::string &path) {
	const Path p(path);
	if (File::IsDirectory(p)) {
		const Path pack = FindPackRoot(p);
		if (!pack.empty()) {
			// a game id among the folders from the pack up to what was dropped
			for (Path d = pack; !d.empty(); d = d.NavigateUp()) {
				if (IsGameId(d.GetFilename()))
					return NormalId(d.GetFilename());
				if (d == p || !d.CanNavigateUp())
					break;
			}
			// else the pack's own list of the games it's for
			std::string ini;
			if (File::ReadTextFileToString(pack / "textures.ini", &ini)) {
				bool games = false;
				for (const std::string &raw : Lines(ini)) {
					const std::string l = Trim(raw);
					if (StartsWith(l, "[")) {
						games = Lower(l) == "[games]";
						continue;
					}
					const size_t eq = l.find('=');
					if (games && eq != std::string::npos && IsGameId(Trim(l.substr(0, eq))))
						return NormalId(Trim(l.substr(0, eq)));
				}
			}
			return "";
		}
		const Path cheats = FindCheatFile(p);
		return cheats.empty() ? "" : GameIdOf(cheats.ToString());
	}
	if (p.GetFileExtension() == ".ini") {
		std::string text;
		if (File::ReadTextFileToString(p, &text))
			for (const std::string &raw : Lines(text)) {
				const std::string l = Trim(raw);
				if (StartsWith(l, "_S") && IsGameId(l.substr(2)))
					return NormalId(l.substr(2));
			}
		std::string stem = p.GetFilename();
		stem = stem.substr(0, stem.size() - 4);
		return IsGameId(stem) ? NormalId(stem) : "";
	}
	return "";
}

std::string Unpack(const std::string &zip, const std::string &into) {
	const Path dir(into);
	File::CreateFullPath(dir);
#ifdef __APPLE__
	const int r = Run({"/usr/bin/ditto", "-x", "-k", zip, into});
#else
	const int r = Run({"unzip", "-q", "-o", zip, "-d", into});
#endif
	if (r != 0)
		return "";
	// a zip holding one folder: that folder is the mod
	std::vector<File::FileInfo> entries = Entries(dir);
	if (entries.size() == 1 && entries[0].isDirectory)
		return entries[0].fullName.ToString();
	return into;
}

std::string Install(const std::string &path, const std::string &dropName, bool owned, const Recent &game) {
	const Path src(path);
	const std::string shown = Path(path).GetFilename();
	if (game.id.empty())
		return "!" + game.name + " has no game id, so PPSSPP can't load mods for it.";

	// ---- a texture pack: PSP/TEXTURES/<id>
	const Path pack = File::IsDirectory(src) ? FindPackRoot(src) : Path();
	if (!pack.empty()) {
		std::string name = !Generic(dropName) ? dropName : !Generic(pack.GetFilename()) ? pack.GetFilename() : "Texture pack";
		const Path on = OnPack(game);
		std::string note;
		if (File::Exists(on)) {
			const std::string current = PackName(on);
			if (current == name) {
				File::DeleteDirRecursively(on);  // the same mod again: replace it
			} else {
				const Path off = OffPack(game, current);
				if (File::Exists(off))
					File::DeleteDirRecursively(off);
				if (!File::Rename(on, off))
					return "!Couldn't switch off the texture pack “" + current + "”. Is the settings folder read-only?";
				note = " “" + current + "” is now off: PPSSPP uses one texture pack at a time.";
			}
		}
		const Path sameOff = OffPack(game, name);
		if (File::Exists(sameOff))
			File::DeleteDirRecursively(sameOff);
		File::CreateFullPath(TexDir());
		const bool moved = owned && File::Rename(pack, on);
		if (!moved && !CopyDir(pack, on)) {
			File::DeleteDirRecursively(on);
			return "!Couldn't copy “" + name + "”. Is the disk full?";
		}
		File::WriteStringToFile(true, name + "\n", on / kMarker);
		g_Config.bReplaceTextures = true;
		return "Added the texture pack “" + name + "” to " + game.name + "." + note;
	}

	// ---- a cheat file: a block in PSP/Cheats/<id>.ini
	Path ini = src;
	if (File::IsDirectory(src))
		ini = FindCheatFile(src);
	if (ini.empty() || ini.GetFileExtension() != ".ini") {
		return "!“" + shown + "” isn't a PSP mod. PSP mods are texture packs (a folder with textures.ini) and cheat "
		       "files (.ini).";
	}
	if (Lower(ini.GetFilename()) == "textures.ini")
		return "!Drop the whole texture pack folder (the one that holds textures.ini), not textures.ini alone.";
	std::string text;
	if (!File::ReadTextFileToString(ini, &text))
		return "!Couldn't read “" + ini.GetFilename() + "”.";
	const std::vector<std::string> cheats = CheatsFor(Lines(text), game.id);
	if (!HasCheats(cheats))
		return "!“" + ini.GetFilename() + "” has no cheats for " + game.name + ".";

	std::string stem = File::IsDirectory(src) ? ini.GetFilename() : dropName;
	if (stem.size() > 4 && Lower(stem.substr(stem.size() - 4)) == ".ini")
		stem.resize(stem.size() - 4);
	const std::string name = !Generic(stem) ? stem : !Generic(dropName) ? dropName : "Cheats";

	const Path file = CheatFile(game);
	std::vector<std::string> lines;
	std::string old;
	if (File::ReadTextFileToString(file, &old))
		lines = Lines(old);
	auto [b, e] = FindBlock(lines, name);
	if (b >= 0)
		lines.erase(lines.begin() + b, lines.begin() + e + 1);  // the same mod again: replace it
	bool header = false;
	for (const std::string &l : lines)
		header = header || StartsWith(Trim(l), "_S");
	if (!header) {
		lines.insert(lines.begin(), "_G " + game.name);
		lines.insert(lines.begin(), "_S " + game.id);
	}
	lines.push_back(kBlockStart + name);
	bool anyOn = false;
	for (const std::string &l : cheats) {
		lines.push_back(l);
		anyOn = anyOn || StartsWith(l, "_C1");
	}
	lines.push_back(kBlockEnd + name);
	File::CreateFullPath(GetSysDirectory(DIRECTORY_CHEATS));
	if (!File::WriteStringToFile(true, Join(lines), file))
		return "!Couldn't write the cheat file for " + game.name + ". Is the disk full?";
	g_Config.bEnableCheats = true;
	g_Config.bReloadCheats = true;
	std::string msg = "Added the cheat file “" + name + "” to " + game.name + ".";
	if (!anyOn)
		msg += " Pick its cheats in the game's pause menu (Esc), Cheats.";
	return msg;
}

std::vector<Mod> List(const Recent &game) {
	std::vector<Mod> out;
	if (game.id.empty())
		return out;
	const Path on = OnPack(game);
	if (File::IsDirectory(on) && (IsPackRoot(on) || File::Exists(on / kMarker)))
		out.push_back({PackName(on), true, Kind::TexturePack});
	const std::string prefix = game.id + " - ";
	for (const File::FileInfo &f : Entries(TexDir())) {
		if (!f.isDirectory || !StartsWith(f.name, prefix) || f.name.size() < prefix.size() + 4 ||
		    f.name.compare(f.name.size() - 4, 4, ".off") != 0)
			continue;
		const std::string fromName = f.name.substr(prefix.size(), f.name.size() - prefix.size() - 4);
		out.push_back({PackName(f.fullName, fromName), false, Kind::TexturePack});
	}
	std::string text;
	if (File::ReadTextFileToString(CheatFile(game), &text)) {
		const std::vector<std::string> lines = Lines(text);
		for (size_t i = 0; i < lines.size(); i++) {
			if (!StartsWith(lines[i], kBlockStart))
				continue;
			Mod m{lines[i].substr(strlen(kBlockStart)), true, Kind::Cheats};
			if (i + 1 < lines.size() && StartsWith(lines[i + 1], kOff))
				m.enabled = false;
			out.push_back(m);
		}
	}
	return out;
}

std::string SetEnabled(const Recent &game, const Mod &mod, bool on) {
	if (mod.kind == Kind::TexturePack) {
		const Path active = OnPack(game);
		const Path off = OffPack(game, mod.name);
		if (on) {
			if (File::Exists(active)) {
				const std::string current = PackName(active);
				if (current == mod.name)
					return "";
				if (!File::Rename(active, OffPack(game, current)))
					return "Couldn't switch off “" + current + "”.";
			}
			if (!File::Rename(off, active))
				return "Couldn't switch on “" + mod.name + "”.";
			g_Config.bReplaceTextures = true;
		} else if (File::Exists(active) && PackName(active) == mod.name) {
			if (!File::Rename(active, off))
				return "Couldn't switch off “" + mod.name + "”.";
		}
		return "";
	}
	const Path file = CheatFile(game);
	std::string text;
	if (!File::ReadTextFileToString(file, &text))
		return "Couldn't read the cheat file of " + game.name + ".";
	std::vector<std::string> lines = Lines(text);
	auto [b, e] = FindBlock(lines, mod.name);
	if (b < 0)
		return "“" + mod.name + "” isn't in the cheat file of " + game.name + " any more.";
	for (int i = b + 1; i < e; i++) {
		std::string &l = lines[i];
		if (on && StartsWith(l, kOff))
			l = l.substr(strlen(kOff));
		else if (!on && !StartsWith(l, kOff))
			l = kOff + l;
	}
	if (!File::WriteStringToFile(true, Join(lines), file))
		return "Couldn't write the cheat file of " + game.name + ".";
	if (on)
		g_Config.bEnableCheats = true;
	g_Config.bReloadCheats = true;
	return "";
}

std::string Folder(const Recent &game) {
	bool packs = false, cheats = false;
	for (const Mod &m : List(game))
		(m.kind == Kind::TexturePack ? packs : cheats) = true;
	if (packs)
		return TexDir().ToString();
	if (cheats)
		return GetSysDirectory(DIRECTORY_CHEATS).ToString();
	return "";
}

}  // namespace Mods
}  // namespace Korys
