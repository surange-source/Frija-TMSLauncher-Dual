#pragma once

// A button in the skill window that keeps a buff or a summon active
namespace AutoSkill {
	bool Hook();
	// Switched by Hook.ini (AutoSkill), called once at startup
	void Enable(bool bEnable);
}
