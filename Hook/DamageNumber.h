#pragma once

// Damage numbers, separate for the player and for everyone else
// TODO: disabled - Hook()/AddOptions() are not injected in Hook.cpp, so Effect_HP/Effect_Miss stay unhooked and the client shows its own numbers
namespace DamageNumber {
	enum Owner {
		kSelf,
		kOthers,
		kOwnerCount
	};

	// Finds the owner of every number, also for DamageSkin. Can be called more than once
	bool Hook();
	// Lets the player hide numbers
	bool AddOptions();

	bool IsVisible(Owner owner);
	// Numbers that are already on the screen stay until they are gone
	void SetVisible(Owner owner, bool bVisible);
	// Keeps both values for the next start
	void Save();
}
