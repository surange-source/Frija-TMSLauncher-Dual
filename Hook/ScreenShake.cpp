#include "pch.h"
#include "ScreenShake.h"

#include "Resources/ClientVersion.h"

namespace {
	// CAnimationDisplayer, the shake is the end of the object: double force, int start time,
	// int end time, double decay. The offset differs per version (see the Update checks)
	size_t ShakeOffset() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? 0x1B0 : 0x190;
	}
	const size_t kShakeSize = 0x18;

	struct ShakeAddresses {
		DWORD dwCtor;
		BYTE ctorCode[8];
		DWORD dwUpdateCheck; // Inside CAnimationDisplayer::Update, where the shake fields are read
		BYTE updateCode[8];
	};
	const ShakeAddresses kShake113 = {
		0x00435CA8, { 0xB8, 0x69, 0x2F, 0xAA, 0x00, 0xE8, 0x6A, 0x4B },
		0x00437AA9, { 0xDD, 0x83, 0x90, 0x01, 0x00, 0x00, 0xDC, 0x1D },
	};
	const ShakeAddresses kShake121 = {
		0x0043B9AC, { 0xB8, 0x9F, 0x6B, 0xC2, 0x00, 0xE8, 0x46, 0x14 },
		0x0043DC54, { 0xDD, 0x83, 0xB0, 0x01, 0x00, 0x00, 0xDC, 0x1D },
	};
	const ShakeAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kShake121 : kShake113;
	}

	// TMS113 CAnimationDisplayer *__thiscall CAnimationDisplayer::CAnimationDisplayer(void *this)
	// The client doesn't initialize the shake and its allocator doesn't clear the memory. With unlucky old data
	// the camera jumps between the edges of the map until the client is closed, because the object is created
	// only once. GMS95 sets these members to 0 in the constructor
	static void* (__thiscall* _CAnimationDisplayer__ctor)(void* ecx) = nullptr;
	void* __fastcall CAnimationDisplayer__ctor_Hook(void* ecx, void* edx) {
		void* pDisplayer = _CAnimationDisplayer__ctor(ecx);
		memset((BYTE*)pDisplayer + ShakeOffset(), 0, kShakeSize);
		return pDisplayer;
	}
}

namespace ScreenShake {
	bool FixInit() {
		// The Update check contains the offsets of the shake, so another layout is never changed
		const ShakeAddresses& a = Addresses();
		if (memcmp((const void*)a.dwUpdateCheck, a.updateCode, sizeof(a.updateCode)) != 0) {
			DEBUG(L"Unable find CAnimationDisplayer::Update");
			return false;
		}
		if (memcmp((const void*)a.dwCtor, a.ctorCode, sizeof(a.ctorCode)) != 0) {
			DEBUG(L"Unable find CAnimationDisplayer::CAnimationDisplayer");
			return false;
		}
		SADDR(&_CAnimationDisplayer__ctor, (ULONG_PTR)a.dwCtor);
		return SHOOK(true, &_CAnimationDisplayer__ctor, CAnimationDisplayer__ctor_Hook);
	}
}
