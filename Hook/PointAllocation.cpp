#include "pch.h"
#include "PointAllocation.h"
#include "Resources/ClientVersion.h"

namespace {
	// CWvsContext::CanSendExclRequest(interval, ignoreDead) is false while the last request has no answer,
	// while the player is dead, and until the interval since the last request or answer is over.
	// Only the interval of these callers becomes 0. The other checks stay
	struct PointAddresses {
		DWORD dwCanSendExclRequest;
		BYTE canSendCode[12];
		DWORD dwGetAdvice;
		DWORD dwAdviceCall;
		DWORD dwAddRest;
	};
	const PointAddresses kPoint113 = {
		0x00487707,
		{ 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0x78, 0x20, 0x00, 0x00, 0x00, 0x75, 0x36 },
		0x0079609F,
		0x008D7B40,
		0x008D7BA7,
	};
	const PointAddresses kPoint121 = {
		0x004A0282,
		{ 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0x88, 0x20, 0x00, 0x00, 0x00, 0x75, 0x36 },
		0x0086B194, // GetIdealStatUp
		0x00A0759E, // In CUIStat::AutoApUp
		0x00A07605,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const PointAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kPoint121 : kPoint113;
	}

	struct RequestPatch {
		DWORD dwInterval; // push 500
		DWORD dwCall; // call CanSendExclRequest
	};
	const RequestPatch kRequests113[] = {
		{ 0x00A3FFFC, 0x00A40004 }, // Add an ability point
		{ 0x00A40182, 0x00A4018A }, // Distribute the ability points automatically
		{ 0x008C41AA, 0x008C41B4 }, // Button of the skill window
		{ 0x00A40335, 0x00A4033A }, // Add a skill point, called by the button
	};
	const RequestPatch kRequests121[] = {
		// The first two push 500 before a mov [ebp - 14h], esi, so the push is not 5 bytes before the call
		{ 0x00BBA815, 0x00BBA81D }, // CWvsContext::SendAbilityUpRequest (one stat)
		{ 0x00BBA99B, 0x00BBA9A3 }, // CWvsContext::SendAbilityUpRequest (all at once)
		{ 0x009E7D71, 0x009E7D7C }, // CUISkill::OnSkillLevelUpButton
		{ 0x00BBAB4E, 0x00BBAB53 }, // CWvsContext::SendSkillUpRequest
	};
	const BYTE kPushInterval[] = { 0x68, 0xF4, 0x01, 0x00, 0x00 };
	const BYTE kCall = 0xE8;

	struct AP_ENTRY {
		int nStat; // 0x40 STR, 0x80 DEX, 0x100 INT, 0x200 LUK
		int nPoint;
	};

	// Fills paEntry, a ZArray, with the points that the secondary stat and then the primary stat still need. 0 if the job has no advice.
	// bKnuckle is only used for a pirate before the second job, who has one button for STR and one for DEX
	// int __cdecl (BasicStat *pStat, int bKnuckle, ZArray<AP_ENTRY> *paEntry), set in HookPrimaryStat()
	static int(__cdecl* GetAdvice)(void* pStat, int bKnuckle, AP_ENTRY** paEntry) = nullptr;

	// add [ecx + edx * 8 - 4], eax: the last entry, the primary stat, gets every point that is left
	const BYTE kAddRestCode[] = { 0x01, 0x44, 0xD1, 0xFC };

	// In the function of the buttons in the skill window (CUISkill::OnSkillLevelUpButton), after every other check.
	// A skill of the first job (job % 100 == 0) jumps to the request at once. For the second, third and fourth job the client
	// first compares the points of that job with the level, and shows a message if earlier points are left
	struct AnyJobAddresses {
		DWORD dwJobCheck; // test edx, edx
		DWORD dwJobJump; // je, right after it
		BYTE jeCode[6];
		DWORD dwAddSkillPoint; // The request the first job jumps to
		BYTE addSkillPointCode[6];
	};
	const AnyJobAddresses kAnyJob113 = {
		0x008C4294, 0x008C4296, { 0x0F, 0x84, 0x07, 0x02, 0x00, 0x00 },
		0x008C44A3, { 0xFF, 0x33, 0x8B, 0x4D, 0xF4, 0xE8 }, // push [ebx]; mov ecx, [ebp - 0xC]; call
	};
	const AnyJobAddresses kAnyJob121 = {
		0x009E7ED6, 0x009E7ED8, { 0x0F, 0x84, 0x3B, 0x02, 0x00, 0x00 },
		0x009E8119, { 0x8B, 0x45, 0xF0, 0x83, 0xB8, 0x44 }, // mov eax, [ebp - 0x10]; cmp [eax + 0xA44], ...
	};
	const AnyJobAddresses& AnyJob() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAnyJob121 : kAnyJob113;
	}
	const BYTE kTestJob[] = { 0x85, 0xD2 };

	// The place matches the client, so it can be switched
	static bool bAnyJobMatched = false;

	// The secondary stat needs nothing, so the client gives all points to the primary stat
	int __cdecl GetAdvice_Hook(void* pStat, int bKnuckle, AP_ENTRY** paEntry) {
		const int nResult = GetAdvice(pStat, bKnuckle, paEntry);
		AP_ENTRY* aEntry = *paEntry;
		if (nResult != 0 && aEntry != nullptr) {
			const DWORD dwCount = ((const DWORD*)aEntry)[-1];
			for (DWORD i = 0; i < dwCount; i++) {
				aEntry[i].nPoint = 0;
			}
		}
		return nResult;
	}

	// Nothing is changed unless every place is where it should be
	bool CheckClient() {
		const PointAddresses& a = Addresses();
		if (memcmp((const void*)a.dwCanSendExclRequest, a.canSendCode, sizeof(a.canSendCode)) != 0) {
			return false;
		}
		const RequestPatch* requests = ClientVersion::Get() == ClientVersion::Id::V121 ? kRequests121 : kRequests113;
		const size_t nRequests = ClientVersion::Get() == ClientVersion::Id::V121 ? _countof(kRequests121) : _countof(kRequests113);
		for (size_t i = 0; i < nRequests; i++) {
			if (memcmp((const void*)requests[i].dwInterval, kPushInterval, sizeof(kPushInterval)) != 0 ||
				*(const BYTE*)requests[i].dwCall != kCall ||
				requests[i].dwCall + 5 + *(const DWORD*)(requests[i].dwCall + 1) != a.dwCanSendExclRequest) {
				return false;
			}
		}
		return true;
	}

	bool ClearInterval(DWORD dwPush) {
		DWORD* pInterval = (DWORD*)(dwPush + 1);
		DWORD dwProtect;
		if (!VirtualProtect(pInterval, sizeof(DWORD), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*pInterval = 0;
		VirtualProtect(pInterval, sizeof(DWORD), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), pInterval, sizeof(DWORD));
		return true;
	}
}

namespace PointAllocation {
	bool RemoveInterval() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the point allocation of the client");
			return false;
		}
		const RequestPatch* requests = ClientVersion::Get() == ClientVersion::Id::V121 ? kRequests121 : kRequests113;
		const size_t nRequests = ClientVersion::Get() == ClientVersion::Id::V121 ? _countof(kRequests121) : _countof(kRequests113);
		bool ok = true;
		for (size_t i = 0; i < nRequests; i++) {
			ok = ClearInterval(requests[i].dwInterval) && ok;
		}
		return ok;
	}

	bool HookPrimaryStat() {
		const PointAddresses& a = Addresses();
		GetAdvice = reinterpret_cast<int(__cdecl*)(void* pStat, int bKnuckle, AP_ENTRY** paEntry)>(a.dwGetAdvice);
		BYTE* pCall = (BYTE*)a.dwAdviceCall;
		DWORD* pOffset = (DWORD*)(a.dwAdviceCall + 1);
		const DWORD dwNext = a.dwAdviceCall + 5;
		if (*pCall != kCall || dwNext + *pOffset != a.dwGetAdvice ||
			memcmp((const void*)a.dwAddRest, kAddRestCode, sizeof(kAddRestCode)) != 0) {
			DEBUG(L"Unable to match the automatic point allocation of the client");
			return false;
		}
		DWORD dwProtect;
		if (!VirtualProtect(pOffset, sizeof(DWORD), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*pOffset = (DWORD)GetAdvice_Hook - dwNext;
		VirtualProtect(pOffset, sizeof(DWORD), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), pCall, 5);
		return true;
	}

	bool HookAnyJob() {
		const AnyJobAddresses& a = AnyJob();
		if (memcmp((const void*)a.dwJobCheck, kTestJob, sizeof(kTestJob)) != 0 ||
			memcmp((const void*)a.dwJobJump, a.jeCode, sizeof(a.jeCode)) != 0 ||
			memcmp((const void*)a.dwAddSkillPoint, a.addSkillPointCode, sizeof(a.addSkillPointCode)) != 0) {
			DEBUG(L"Unable to match the job check of the skill points");
			return false;
		}
		bAnyJobMatched = true;
		return true;
	}

	// Called once at startup from Hook.ini, on the main thread
	bool EnableAnyJob(bool bEnable) {
		if (!bAnyJobMatched) {
			return !bEnable;
		}
		const AnyJobAddresses& a = AnyJob();
		// nop + jmp rel32 with the je's own offset ends at the same place
		BYTE jmp[sizeof(a.jeCode)];
		memcpy(jmp, a.jeCode, sizeof(jmp));
		jmp[0] = 0x90;
		jmp[1] = 0xE9;
		DWORD dwProtect;
		if (!VirtualProtect((void*)a.dwJobJump, sizeof(a.jeCode), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)a.dwJobJump, bEnable ? jmp : a.jeCode, sizeof(a.jeCode));
		VirtualProtect((void*)a.dwJobJump, sizeof(a.jeCode), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)a.dwJobJump, sizeof(a.jeCode));
		return true;
	}
}
