#include "pch.h"
#include "ActionLock.h"
#include "Resources/ClientVersion.h"

namespace {

	// An attack, a skill or a hit sets the alert timer of CUserLocal (at +0x394 in TMS113,
	// +0x440 in TMS121) to 5000, and the client clears it when the action is over.
	// While it is positive, these places show a message of the string pool instead of doing their work.
	// Other places read it without a message, such as sitting down. They stay as they are
	struct LockPatch {
		DWORD dwJump; // jle, skips the message
		BYTE distance;
		DWORD dwMessage; // push <message>
		BYTE message; // The string pool id: 0xCA in TMS113, 0xC9 in TMS121
	};
	const LockPatch kLocks113[] = {
		{ 0x0050249A, 0x11, 0x005024A6, 0xCA }, // Put on, take off and move equipment
		{ 0x00542B79, 0x11, 0x00542B85, 0xCA }, // CField::SendTransferChannelRequest
		{ 0x00836F18, 0x14, 0x00836F24, 0xCA }, // Enhance equipment with a scroll
		{ 0x00A2111B, 0x14, 0x00A21127, 0xCA }, // CWvsContext::SendMigrateToShopRequest
		{ 0x00A2EE7F, 0x14, 0x00A2EE8B, 0xCA }, // CWvsContext::SendMigrateToITCRequest
		{ 0x00A406E8, 0x14, 0x00A406F4, 0xCA }, // Call or dismiss a pet
		{ 0x00A4495C, 0x0D, 0x00A44961, 0xCA }, // Manage the hired merchant
		{ 0x00A48909, 0x0D, 0x00A4890E, 0xCA }, // Manage the hired merchant
	};
	const LockPatch kLocks121[] = {
		{ 0x00530EF5, 0x11, 0x00530F01, 0xC9 }, // CDraggableItem::CanPerformAction (equipment)
		{ 0x00585457, 0x11, 0x00585463, 0xC9 }, // CField::SendTransferChannelRequest
		{ 0x0093EEE4, 0x14, 0x0093EEF0, 0xC9 }, // Enhance equipment with a scroll
		{ 0x00B96F18, 0x14, 0x00B96F24, 0xC9 }, // CWvsContext::SendMigrateToShopRequest
		{ 0x00BA6CDD, 0x14, 0x00BA6CE9, 0xC9 }, // CWvsContext::SendMigrateToITCRequest
		{ 0x00BBAF0E, 0x14, 0x00BBAF1A, 0xC9 }, // CWvsContext::SendActivatePetRequest
		{ 0x00BBF541, 0x0D, 0x00BBF546, 0xC9 }, // CWvsContext::OnEntrustedShopCheckResult (hired merchant)
		{ 0x00BC3D4F, 0x0D, 0x00BC3D54, 0xC9 }, // Manage the hired merchant
	};
	const BYTE kJle = 0x7E;
	const BYTE kJmp = 0xEB;

	// Nothing is changed unless every place is where it should be
	bool CheckClient(const LockPatch* locks, size_t nCount) {
		for (size_t i = 0; i < nCount; i++) {
			const BYTE* pJump = (const BYTE*)locks[i].dwJump;
			const BYTE kPushMessage[] = { 0x68, locks[i].message, 0x00, 0x00, 0x00 };
			if (pJump[0] != kJle || pJump[1] != locks[i].distance ||
				memcmp((const void*)locks[i].dwMessage, kPushMessage, sizeof(kPushMessage)) != 0) {
				return false;
			}
		}
		return true;
	}

	bool WriteJump(DWORD dwAddress) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, 1, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(BYTE*)dwAddress = kJmp;
		VirtualProtect((void*)dwAddress, 1, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, 1);
		return true;
	}
}

namespace ActionLock {
	bool Remove() {
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const LockPatch* locks = bIs121 ? kLocks121 : kLocks113;
		const size_t nCount = bIs121 ? _countof(kLocks121) : _countof(kLocks113);
		if (!CheckClient(locks, nCount)) {
			DEBUG(L"Unable to match the action locks of the client");
			return false;
		}
		bool ok = true;
		for (size_t i = 0; i < nCount; i++) {
			ok = WriteJump(locks[i].dwJump) && ok;
		}
		return ok;
	}
}
