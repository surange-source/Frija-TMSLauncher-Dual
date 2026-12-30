#pragma once
#include <string>

namespace Config {
	// Loaded from Hook.ini, default values are in Config.cpp
	extern std::string ServerAddr;
	extern unsigned short LoginServerPort;
	extern std::string WindowTitle;
	// Use flash jump by pressing the jump key again in the air
	extern bool IsDoubleJump;
	// Shoot at a monster next to the player instead of swinging the weapon
	extern bool IsNoMeleeSwing;
	// Change equipment, channel and so on right after an attack or a hit
	extern bool IsNoActionLock;
	// Give all points to the primary stat of the job in the automatic distribution
	extern bool IsPrimaryStatOnly;
	// Let a woman propose with an engagement ring box, and two women marry
	extern bool IsSameSexMarriage;
	// Spend skill points on a later job before earlier jobs are used up
	extern bool IsNoSkillJobLimit;
	// Wear the cash equipment of the other gender
	extern bool IsNoCashGenderLimit;
	// Cast buffs automatically when they run out
	extern bool IsAutoSkill;
	// Cast Spirit Claw (4121006) without throwing stars
	extern bool IsSpiritClawNoConsume;
	// Keep the status bar, FadeYesNo windows, FadeWnd menus, screen messages and the HP/MP flash
	// on the 800x600 X coordinates
	extern bool IsLeftAlignedUI;
	// Expand the quick slots to 26 (13x2) with the wide art on wide screens
	extern bool IsLongQuickSlot;
	bool Load();

	// Socket
	const bool IsSendConnectKey = false;
	const std::string ConnectKey = "secret";
	const unsigned char RecvXOR = 0x00; // 0xC
	const unsigned char SendXOR = 0x00; // 0xC0
	// ResMan
	// If set MapleWZKey 0 will use maple version as wz key
	// To prevent WZ file unpacking, it's recommended to save MapleWZKey greater than 2000
	const unsigned int MapleWZKey = 0;
	// DamageSkin
	// Your own damage skin on a server that doesn't send one. Needs Effect2.wz, 0 keeps the original look
	const int DamageSkinID = 0;
	// DamageCap
	// Max damage on a server that doesn't announce its own. Up to 2147483647, 0 keeps the original value
	const double MaxDamage = 2100000000;
	// AttackLimit
	// Count a total attack or defense of more than 1999, weapon or magic, of the player and of monsters, accuracy and avoidability
	// of the player above 999, and hits of monsters above 199,999. Limits the chance to avoid a magic attack to 80%, thieves 95%
	const bool IsNoAttackLimit = true;
	// MaxHp
	// HP and MP up to 999,999 instead of 30,000 on a server that sends it (the server must append the same tail)
	const bool IsMoreHp = true;
	// MaxLevel
	// Levels up to 999 instead of 255 on a server that sends them
	const bool IsHighLevel = true;
	// BuffTime
	// Show the last 60 seconds of a buff on its icon
	const bool IsShowBuffTime = true;
	// Wnd
	const bool IsMultipleClient = true;
	// Logo
	// Skip the opening logo
	const bool IsSkipLogo = true;
	// LoginUI
	// Remove find account, find password, soft keyboard, join and official website
	const bool IsRemoveLoginButtons = true;
	// Resolution
	// Add a resolution combo box to the system option window, TMS113 and TMS121. Needs UI2.wz
	const bool IsChangeResolution = true;
	// SkillEffect
	// Add the opacity of skill effects to the system option window, TMS113 and TMS121. Needs IsChangeResolution
	const bool IsChangeSkillEffect = true;
	// DamageNumber
	// Add the visibility of damage numbers to the system option window. Needs IsChangeResolution
	const bool IsChangeDamageNumber = true;
	// PointAllocation
	// Add ability and skill points as fast as the player clicks
	const bool IsFastPointAllocation = true;
	// StatWindow
	// Write the numbers in the detail window of the stat window with Chinese units
	const bool IsChineseStatDetail = true;
	// Use a wider background for the detail window of the stat window. Needs UI2.wz
	const bool IsWideStatDetail = true;
	// NpcDialog
	// The NPC dialog grows with its text up to this percentage of the screen height. 0 keeps the original limit
	const int NpcDialogHeight = 75;
	// Pixels that one notch of the mouse wheel scrolls in the NPC dialog, a multiple of 8. 0 keeps the original 8
	const int NpcDialogWheel = 64;
	// MemorySaver
	// Don't map Character2.wz and the following ones into memory. Leaves more addresses for everything else
	const bool IsUnmapCharacter = true;
	// Release resources that weren't used for 3 minutes, all unused ones when memory runs low
	const bool IsReleaseMemory = true;
	// HighAddress::FixConversions runs in every build. This switch only enables
	// HighAddress::OccupyLow, the Debug-only test that occupies all addresses
	// below 2GB so the client allocates above them from the start. Keep it off:
	// passing the test proves little, turn it on again after address changes
	const bool IsHighAddressTest = false;
} 