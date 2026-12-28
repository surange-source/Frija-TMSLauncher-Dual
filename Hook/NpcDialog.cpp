#include "pch.h"
#include "NpcDialog.h"
#include "Resolution.h"
#include "Resources/ClientVersion.h"

namespace {
	// CUtilDlgEx::GetCTHeight_Max, the highest text without a scroll bar.
	// Only CUtilDlgEx::Layout_GEN calls it. Everything else in the dialog is placed from the height chosen there.
	// Layout_GEN adds the frame and the row of buttons to the height of the text.
	// The call in CCtrlScrollBar::OnMouseWheel. The arrows of the scroll bar have calls of their own.
	// CUtilDlgEx::OnChildNotify is virtual function 7 in both versions.
	struct NpcAddresses {
		DWORD dwGetMaxTextHeight;
		DWORD dwAddFrame;
		DWORD dwDoPrevNext;
		DWORD dwWheelCall;
		DWORD dwOnChildNotify;
		DWORD dwOnChildNotifySlot; // CUtilDlgEx::`vftable' + 7
		DWORD dwStep;
	};
	const BYTE kGetMaxTextHeightCode113[] = {
		0x8B, 0x41, 0x74, // mov eax, [ecx+74h], the type of the dialog
		0x83, 0xF8, 0x08, // cmp eax, 8
		0x77, 0x17, // ja
		0xFF, 0x24, 0x85, 0x01, 0x38, 0x9C, 0x00, // jmp ds:009C3801[eax*4]
		0xB8, 0xF0, 0x00, 0x00, 0x00, // mov eax, 240
		0xC3 // ret
	};
	const BYTE kGetMaxTextHeightCode121[] = {
		0x8B, 0x81, 0x8C, 0x00, 0x00, 0x00, // mov eax, [ecx+8Ch], the type of the dialog
		0x83, 0xF8, 0x09, // cmp eax, 9
		0x77, 0x1D, // ja
		0xFF, 0x24, 0x85, 0x5E, 0x10, 0xB2, 0x00, // jmp ds:00B2105E[eax*4]
		0xB8, 0xF0, 0x00, 0x00, 0x00, // mov eax, 240
		0xC3 // ret
	};
	const NpcAddresses kNpc113 = {
		0x009C37DF, 0x009CBACF, 0x004E57FD, 0x004E566C, 0x009CB284, 0x00B22EF0 + 7 * sizeof(DWORD), 0x009CB2A8,
	};
	const NpcAddresses kNpc121 = {
		0x00B21033, 0x00B2A09C, 0x005089C6, 0x00508835, 0x00B297B2, 0x00CB9AE8 + 7 * sizeof(DWORD), 0x00B297D6,
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const NpcAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kNpc121 : kNpc113;
	}
	const BYTE* GetMaxTextHeightCode(size_t& nCode) {
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			nCode = sizeof(kGetMaxTextHeightCode121);
			return kGetMaxTextHeightCode121;
		}
		nCode = sizeof(kGetMaxTextHeightCode113);
		return kGetMaxTextHeightCode113;
	}
	const BYTE kAddFrameCode[] = { 0x83, 0xC0, 0x56 }; // add eax, 86, in both versions
	const BYTE kStepCode[] = { 0xC1, 0xE0, 0x03 }; // shl eax, 3, in both versions
	const size_t kParentOffset = 0x24; // CCtrlWnd, the window of the scroll bar, in both versions
	const size_t kOnChildNotifyIndex = 7; // Virtual function, in both versions

	const int kOldMaxTextHeight = 240; // Text, yes or no, and list. The other types have limits of their own
	const int kFrameHeight = 86;
	const int kStepSize = 8;

	// Set in RaiseHeight() / HookWheel()
	static int(__thiscall* CUtilDlgEx__GetCTHeight_Max)(void* ecx) = nullptr;
	static void(__thiscall* CCtrlScrollBar__DoPrevNext)(void* ecx, int delta) = nullptr;
	static int nPercent = 0;
	static int nWheelSteps = 1;

	int __fastcall CUtilDlgEx__GetCTHeight_Max_Hook(void* ecx, void* edx) {
		const int height = CUtilDlgEx__GetCTHeight_Max(ecx);
		if (height != kOldMaxTextHeight) {
			return height;
		}
		// The resolution can change between two dialogs
		const int newHeight = Resolution::GetWindowAreaHeight() * nPercent / 100 - kFrameHeight;
		return newHeight > kOldMaxTextHeight ? newHeight : kOldMaxTextHeight;
	}

	// Every scroll bar of the client gets here. A step can be a whole row in other windows, so they stay as they are
	void __fastcall CCtrlScrollBar__DoPrevNext_Hook(void* ecx, void* edx, int delta) {
		const DWORD* const* pParent = *(const DWORD* const* const*)((const BYTE*)ecx + kParentOffset);
		if (pParent != nullptr && (*pParent)[kOnChildNotifyIndex] == Addresses().dwOnChildNotify) {
			delta *= nWheelSteps;
		}
		CCtrlScrollBar__DoPrevNext(ecx, delta); // Stops at both ends
	}

	bool IsCallTo(DWORD dwCall, DWORD dwTarget) {
		return *(const BYTE*)dwCall == 0xE8 && dwCall + 5 + *(const DWORD*)(dwCall + 1) == dwTarget;
	}

	bool WriteCall(DWORD dwCall, void* pTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwCall, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)(dwCall + 1) = (DWORD)pTarget - (dwCall + 5);
		VirtualProtect((void*)dwCall, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwCall, 5);
		return true;
	}
}

namespace NpcDialog {
	bool RaiseHeight(int percent) {
		const NpcAddresses& a = Addresses();
		CUtilDlgEx__GetCTHeight_Max = reinterpret_cast<int(__thiscall*)(void*)>(a.dwGetMaxTextHeight);
		size_t nCode = 0;
		const BYTE* pCode = GetMaxTextHeightCode(nCode);
		if (memcmp((const void*)a.dwGetMaxTextHeight, pCode, nCode) != 0 ||
			memcmp((const void*)a.dwAddFrame, kAddFrameCode, sizeof(kAddFrameCode)) != 0) {
			DEBUG(L"Unable to match the NPC dialog of the client");
			return false;
		}
		nPercent = percent;
		return SHOOK(true, &CUtilDlgEx__GetCTHeight_Max, CUtilDlgEx__GetCTHeight_Max_Hook);
	}

	bool HookWheel(int distance) {
		const NpcAddresses& a = Addresses();
		CCtrlScrollBar__DoPrevNext = reinterpret_cast<void(__thiscall*)(void*, int)>(a.dwDoPrevNext);
		if (!IsCallTo(a.dwWheelCall, a.dwDoPrevNext) || *(const DWORD*)a.dwOnChildNotifySlot != a.dwOnChildNotify ||
			memcmp((const void*)a.dwStep, kStepCode, sizeof(kStepCode)) != 0) {
			DEBUG(L"Unable to match the scroll bar of the NPC dialog");
			return false;
		}
		nWheelSteps = max(1, distance / kStepSize);
		return WriteCall(a.dwWheelCall, CCtrlScrollBar__DoPrevNext_Hook);
	}
}
