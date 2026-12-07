//
//  CocoaBarItems.mm
//  PPSSPP
//
//  Created by Serena on 06/02/2023.
//
//  korys kool konsoles: the PSP app's Mac menu bar is the family's (common/DESIGN.md, "Menus"): PSP, File, Game,
//  Controls, Window, and nothing else. The table and what each item does live in UI/KorysHome.cpp (Korys::MenuBar,
//  Korys::MenuRun, on PPSSPP's own functions); this file only turns the table into the Mac's menus. It also tells the
//  home screen where a file is being dragged over the window (SDL itself only reports the drop) and shows the
//  tiles' right-click menu as the Mac's own menu.
//

#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <objc/message.h>

#include <functional>
#include <string>
#include <vector>

#include "UI/PSPNSApplicationDelegate.h"
#include "UI/KorysBridge.h"

// SDL/SDLMain.cpp: window points -> the interface's units
float KorysPointsToUI();

@interface KorysMenus : NSObject <NSMenuDelegate, NSMenuItemValidation>
+ (instancetype)shared;
- (void)install;
@end

@interface KorysPopupTarget : NSObject {
@public
	std::vector<std::function<void()>> actions;
}
- (void)pick:(NSMenuItem *)item;
@end

static NSString *Str(const std::string &s) {
	return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}

// ---- the menu bar ------------------------------------------------------------------------------------------------------

@implementation KorysMenus {
	NSMenu *_game;
	NSMenu *_controls;
}

+ (instancetype)shared {
	static KorysMenus *menus;
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		menus = [KorysMenus new];
	});
	return menus;
}

- (NSMenuItem *)itemFor:(const Korys::MenuItem &)it {
	if (it.cmd == Korys::Cmd::Separator)
		return [NSMenuItem separatorItem];
	SEL action = @selector(run:);
	id target = self;
	switch (it.cmd) {
	case Korys::Cmd::About: action = @selector(about:); break;
	case Korys::Cmd::Hide: action = @selector(hide:); target = NSApp; break;
	case Korys::Cmd::HideOthers: action = @selector(hideOtherApplications:); target = NSApp; break;
	case Korys::Cmd::ShowAll: action = @selector(unhideAllApplications:); target = NSApp; break;
	case Korys::Cmd::Quit: action = @selector(terminate:); target = NSApp; break;  // SDL: a clean quit, no question
	case Korys::Cmd::Minimize: action = @selector(minimize:); break;
	case Korys::Cmd::ShowSaves: action = @selector(showSaves:); break;
	default: break;
	}
	NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@(it.title) action:action keyEquivalent:@(it.key)];
	item.target = target;
	item.tag = (NSInteger)it.cmd;
	NSEventModifierFlags mask = 0;
	if (it.mods & Korys::MOD_CMD)
		mask |= NSEventModifierFlagCommand;
	if (it.mods & Korys::MOD_CTRL)
		mask |= NSEventModifierFlagControl;
	if (it.mods & Korys::MOD_ALT)
		mask |= NSEventModifierFlagOption;
	item.keyEquivalentModifierMask = mask;
	return item;
}

- (void)install {
	// no menu items of the Mac's own making ("Enter Full Screen" twice, tab bar items)
	[[NSUserDefaults standardUserDefaults] setBool:NO forKey:@"NSFullScreenMenuItemEverywhere"];
	NSWindow.allowsAutomaticWindowTabbing = NO;

	NSMenu *bar = [[NSMenu alloc] initWithTitle:@"MainMenu"];
	for (const Korys::Menu &m : Korys::MenuBar()) {
		NSMenu *menu = [[NSMenu alloc] initWithTitle:@(m.title)];
		const std::string title = m.title;
		for (const Korys::MenuItem &it : m.items) {
			if (it.cmd == Korys::Cmd::Players) {
				[menu addItemWithTitle:@"No controller: plug one in to play" action:nil keyEquivalent:@""];
				continue;
			}
			[menu addItem:[self itemFor:it]];
		}
		if (title == "Game")
			_game = menu;
		if (title == "Controls") {
			_controls = menu;
			menu.delegate = self;  // the "Player 1: ..." lines are filled in when it opens
		}
		NSMenuItem *holder = [[NSMenuItem alloc] initWithTitle:@(m.title) action:nil keyEquivalent:@""];
		holder.submenu = menu;
		[bar addItem:holder];
	}
	[NSApp setMainMenu:bar];
}

- (void)run:(NSMenuItem *)item {
	Korys::MenuRun((Korys::Cmd)item.tag);
}

- (void)about:(id)sender {
	NSDictionary *options = @{
		@"ApplicationName": @"PSP",
		@"Credits": [[NSAttributedString alloc] initWithString:@"Plays PSP games with PPSSPP, free software (GPL 2.0 or later)."],
	};
	[NSApp orderFrontStandardAboutPanelWithOptions:options];
}

- (void)minimize:(id)sender {
	NSWindow *w = NSApp.keyWindow ?: NSApp.mainWindow;
	[w miniaturize:sender];
}

- (void)showSaves:(id)sender {
	Korys::OpenFolder(Korys::SettingsFolder());
}

- (BOOL)validateMenuItem:(NSMenuItem *)item {
	switch ((Korys::Cmd)item.tag) {
	case Korys::Cmd::Pause:
		item.title = Korys::GamePaused() ? @"Resume" : @"Pause";
		return Korys::GameRunning();
	case Korys::Cmd::Restart:
	case Korys::Cmd::SaveState:
	case Korys::Cmd::LoadState:
	case Korys::Cmd::BackToHome:
		return Korys::GameRunning();  // the Game menu works only while a game runs
	default:
		return YES;
	}
}

- (void)menuNeedsUpdate:(NSMenu *)menu {
	if (menu != _controls)
		return;
	// the players first: "Player 1: <controller>", or a plain hint with none connected
	while (menu.numberOfItems > 0 && !menu.itemArray.firstObject.isSeparatorItem)
		[menu removeItemAtIndex:0];
	std::vector<std::string> players = Korys::Players();
	if (players.empty())
		players.push_back("No controller: plug one in to play");
	for (size_t i = 0; i < players.size(); i++)
		[menu insertItemWithTitle:Str(players[i]) action:nil keyEquivalent:@"" atIndex:(NSInteger)i];
}
@end

// ---- the tiles' right-click menu ---------------------------------------------------------------------------------------

@implementation KorysPopupTarget
- (void)pick:(NSMenuItem *)item {
	const size_t i = (size_t)item.tag;
	if (i < actions.size() && actions[i])
		Korys::RunOnUI(actions[i]);
}
@end

namespace Korys {
void ShowNativePopup(const std::vector<PopupItem> &items) {
	std::vector<PopupItem> copy = items;
	dispatch_async(dispatch_get_main_queue(), ^{
		KorysPopupTarget *target = [KorysPopupTarget new];  // kept: the menu doesn't hold its target
		NSMenu *menu = [[NSMenu alloc] initWithTitle:@""];
		menu.autoenablesItems = NO;
		for (const PopupItem &it : copy) {
			if (it.separator) {
				[menu addItem:[NSMenuItem separatorItem]];
				continue;
			}
			NSMenuItem *item = nil;
			if (it.header) {
				if (@available(macOS 14.0, *)) {
					item = [NSMenuItem sectionHeaderWithTitle:Str(it.title)];
				} else {
					item = [[NSMenuItem alloc] initWithTitle:Str(it.title) action:nil keyEquivalent:@""];
					item.enabled = NO;
				}
				[menu addItem:item];
				continue;
			}
			item = [[NSMenuItem alloc] initWithTitle:Str(it.title) action:@selector(pick:) keyEquivalent:@""];
			item.target = target;
			item.tag = (NSInteger)target->actions.size();
			item.enabled = it.enabled;
			if (it.checkable)
				item.state = it.checked ? NSControlStateValueOn : NSControlStateValueOff;
			target->actions.push_back(it.action);
			[menu addItem:item];
		}
		[menu popUpMenuPositioningItem:nil atLocation:[NSEvent mouseLocation] inView:nil];
	});
}
}  // namespace Korys

// ---- where a file is dragged over the window ---------------------------------------------------------------------------
// SDL's window (SDLWindow) takes drops but reports only the drop itself. These hooks pass the spot on to the home screen
// (Korys::DragOver), then let SDL do what it always does.

static IMP s_entered, s_updated, s_exited, s_perform, s_conclude, s_ended;
static NSDragOperation s_lastOp = NSDragOperationGeneric;

static void KorysDragAt(id window, id<NSDraggingInfo> info, bool over) {
	NSView *view = ((NSWindow *)window).contentView;
	if (!view)
		return;
	const NSPoint p = [view convertPoint:[info draggingLocation] fromView:nil];
	const CGFloat y = view.isFlipped ? p.y : view.bounds.size.height - p.y;
	Korys::DragOver(over, (float)p.x * KorysPointsToUI(), (float)y * KorysPointsToUI());
}

static NSDragOperation K_entered(id self, SEL cmd, id<NSDraggingInfo> info) {
	KorysDragAt(self, info, true);
	s_lastOp = s_entered ? ((NSDragOperation(*)(id, SEL, id))s_entered)(self, cmd, info) : NSDragOperationGeneric;
	return s_lastOp;
}

static NSDragOperation K_updated(id self, SEL cmd, id<NSDraggingInfo> info) {
	KorysDragAt(self, info, true);
	return s_updated ? ((NSDragOperation(*)(id, SEL, id))s_updated)(self, cmd, info) : s_lastOp;
}

static void K_exited(id self, SEL cmd, id<NSDraggingInfo> info) {
	Korys::DragOver(false, -1, -1);
	if (s_exited)
		((void (*)(id, SEL, id))s_exited)(self, cmd, info);
}

static BOOL K_perform(id self, SEL cmd, id<NSDraggingInfo> info) {
	KorysDragAt(self, info, false);  // where it was let go; SDL's drop event follows
	return s_perform ? ((BOOL(*)(id, SEL, id))s_perform)(self, cmd, info) : NO;
}

static void K_conclude(id self, SEL cmd, id<NSDraggingInfo> info) {
	Korys::DragOver(false, -1, -1);
	if (s_conclude)
		((void (*)(id, SEL, id))s_conclude)(self, cmd, info);
}

static void K_ended(id self, SEL cmd, id<NSDraggingInfo> info) {
	Korys::DragOver(false, -1, -1);
	if (s_ended)
		((void (*)(id, SEL, id))s_ended)(self, cmd, info);
}

// Puts `mine` in place of the class's own method (or adds it); returns the class's own one, if it had one.
static IMP KorysHook(Class cls, SEL sel, IMP mine) {
	Method own = nullptr;
	unsigned int count = 0;
	Method *list = class_copyMethodList(cls, &count);
	for (unsigned int i = 0; i < count; i++)
		if (method_getName(list[i]) == sel)
			own = list[i];
	free(list);
	const char *types = own ? method_getTypeEncoding(own)
	                        : protocol_getMethodDescription(@protocol(NSDraggingDestination), sel, NO, YES).types;
	if (!types)
		return nullptr;
	IMP orig = own ? method_getImplementation(own) : nullptr;
	class_replaceMethod(cls, sel, mine, types);
	return orig;
}

static void KorysInstallDragHooks() {
	Class cls = objc_getClass("SDLWindow");
	if (!cls)
		return;
	s_entered = KorysHook(cls, @selector(draggingEntered:), (IMP)K_entered);
	s_updated = KorysHook(cls, @selector(draggingUpdated:), (IMP)K_updated);
	s_exited = KorysHook(cls, @selector(draggingExited:), (IMP)K_exited);
	s_perform = KorysHook(cls, @selector(performDragOperation:), (IMP)K_perform);
	s_conclude = KorysHook(cls, @selector(concludeDragOperation:), (IMP)K_conclude);
	s_ended = KorysHook(cls, @selector(draggingEnded:), (IMP)K_ended);
}

namespace Korys {
void OpenFolderMac(const std::string &path) {
	NSURL *url = [NSURL fileURLWithPath:Str(path) isDirectory:YES];
	dispatch_async(dispatch_get_main_queue(), ^{
		[NSWorkspace.sharedWorkspace openURL:url];
	});
}
}  // namespace Korys

// ---- what SDLMain calls ------------------------------------------------------------------------------------------------

extern "C" {

void OSXHideBars() {
	[NSApplication.sharedApplication setPresentationOptions:NSApplicationPresentationAutoHideDock |
	                                                        NSApplicationPresentationAutoHideMenuBar];
}


// ---- leaving a game with the controller
// The two small middle buttons held together (View + Menu on an Xbox pad, Create + Options on a PlayStation one,
// - and + on a Switch one) for a second put the game away, like "Back to Home" in the Game menu. Read straight from
// the Mac's own controller list, by name, so nothing has to be linked and the emulator's own controller code is
// left alone.
}  // extern "C"

static BOOL KorysComboHeld(void) {
	static Class gc;
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		dlopen("/System/Library/Frameworks/GameController.framework/GameController", RTLD_LAZY);
		gc = NSClassFromString(@"GCController");
	});
	if (!gc)
		return NO;
	@try {
		NSArray *pads = ((id (*)(id, SEL))objc_msgSend)((id)gc, sel_registerName("controllers"));
		for (id pad in pads) {
			id ext = [pad valueForKey:@"extendedGamepad"];
			if (!ext || ext == [NSNull null])
				continue;
			id menu = [ext valueForKey:@"buttonMenu"];
			id options = [ext valueForKey:@"buttonOptions"];
			if (menu && options && menu != [NSNull null] && options != [NSNull null] &&
			    [[menu valueForKey:@"pressed"] boolValue] && [[options valueForKey:@"pressed"] boolValue])
				return YES;
		}
	} @catch (NSException *e) {
	}
	return NO;
}

extern "C" {

bool OSXComboHeld() {
	return KorysComboHeld();
}

int OSXTopStrip() {
	NSScreen *screen = NSScreen.screens.firstObject;
	if (screen && [screen respondsToSelector:@selector(safeAreaInsets)]) {
		CGFloat top = screen.safeAreaInsets.top;
		if (top > 0.5 && top < 100)
			return (int)(top + 0.5);
	}
	return 0;
}

void initializeOSXExtras() {
	[NSApplication.sharedApplication setDelegate:[PSPNSApplicationDelegate sharedAppDelegate]];
	[[KorysMenus shared] install];
	KorysInstallDragHooks();
}

void OSXShowInFinder(const char *path) {
	NSURL *url = [NSURL fileURLWithPath:@(path)];
	[NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[url]];
}

void OSXOpenURL(const char *url) {
	NSURL *nsURL = [NSURL URLWithString:@(url)];
	[NSWorkspace.sharedWorkspace openURL:nsURL];
}

}  // extern "C"
