#include "pch.h"
#include "AvatarPath.h"
#include "ResMan.h"
#include "Resources/ClientVersion.h"

#include <unordered_map>

namespace {
	// The client tells the kind of an id by id / 10000 and knows only 2 as a face and 3 as a hair.
	// An id of another kind has no path, and a path without a picture closes the client

	// ZXString<unsigned short> *__cdecl get_equip_data_path(ZXString<unsigned short> *result, int nItemID)
	// eax is id / 10000 and at least 2, nItemID is at [ebp+0Ch]. The addresses differ per version
	struct AvatarAddresses {
		DWORD dwKindSwitch;
		DWORD dwNextKind;
		DWORD dwFacePath;
		DWORD dwHairPath;
		DWORD dwStyleKind; // In CUtilDlgEx::SetUtilDlgEx_AVATAR, the window of the stylists. eax is the first id of the list. The result decides for the whole list
		DWORD dwLastCharacterKind; // In CItemInfo: cmp edi, 3. Up to this kind the data is in Character, above it in Item
		DWORD dwGetObjectCall; // In IWzResMan::GetObjectA, the method that ResMan::Exists calls
	};
	const AvatarAddresses kAvatar113 = { 0x006042E1, 0x006042EB, 0x0060434E, 0x00604321, 0x009CB822, 0x0060E964, 0x00404AC6 };
	const AvatarAddresses kAvatar121 = { 0x006768FE, 0x00676910, 0x006769CA, 0x00676998, 0x00B29DE9, 0x0068448F, 0x00403B3A };
	// An unknown version uses the TMS113 addresses and fails every check below
	const AvatarAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kAvatar121 : kAvatar113;
	}
	const size_t kStyleKindSize = 28;
	enum StyleKind { kFaceStyle, kHairStyle, kSkinStyle };

	const int kLastKind = 8;

	// Both are in every Character.wz
	const int kDefaultFace = 20000;
	const int kDefaultHair = 30000;

	static std::unordered_map<int, int> drawn; // id -> the id whose picture is used

	bool IsFace(int nKind) {
		return nKind == 2 || nKind == 5 || nKind == 8;
	}

	bool IsHair(int nKind) {
		return nKind == 3 || nKind == 4 || nKind == 6 || nKind == 7;
	}

	// The client also closes if a face has no default expression, which some converted files lack
	bool HasPicture(int nID, bool bFace) {
		wchar_t sPath[64];
		swprintf_s(sPath, L"Character/%s/%08d.img/default", bFace ? L"Face" : L"Hair", nID);
		return ResMan::Exists(sPath);
	}

	// The same style in its first color, otherwise the default one
	int FindPicture(int nID, bool bFace) {
		if (HasPicture(nID, bFace)) {
			return nID;
		}
		const int nFirstColor = bFace ? nID - nID / 100 % 10 * 100 : nID - nID % 10;
		const int nResult = HasPicture(nFirstColor, bFace) ? nFirstColor : bFace ? kDefaultFace : kDefaultHair;
		DEBUG(L"No picture for the hair or face " + std::to_wstring(nID) + L", drawing " + std::to_wstring(nResult));
		return nResult;
	}

	// The client builds the path from the id it finds here afterwards
	int __cdecl Resolve(int* pID) {
		const bool bFace = IsFace(*pID / 10000);
		auto it = drawn.find(*pID);
		if (it == drawn.end()) {
			it = drawn.emplace(*pID, FindPicture(*pID, bFace)).first;
		}
		*pID = it->second;
		return bFace;
	}

	// The jump targets of the switch in get_equip_data_path, per version
	const DWORD kFacePath113 = 0x0060434E;
	const DWORD kHairPath113 = 0x00604321;
	const DWORD kNextKind113 = 0x006042EB;
	const DWORD kFacePath121 = 0x006769CA;
	const DWORD kHairPath121 = 0x00676998;
	const DWORD kNextKind121 = 0x00676910;

	__declspec(naked) void KindSwitch_Hook() {
		__asm {
			cmp eax, kLastKind
			ja other
			lea eax, [ebp + 0x0C]
			push eax
			call Resolve
			add esp, 4
			test eax, eax
			jz hair
			jmp kFacePath113
		hair:
			jmp kHairPath113
		other:
			jmp kNextKind113
		}
	}

	// The same hook for TMS121, whose switch jumps to its own paths
	__declspec(naked) void KindSwitch_Hook121() {
		__asm {
			cmp eax, kLastKind
			ja other
			lea eax, [ebp + 0x0C]
			push eax
			call Resolve
			add esp, 4
			test eax, eax
			jz hair
			jmp kFacePath121
		hair:
			jmp kHairPath121
		other:
			jmp kNextKind121
		}
	}

	int __cdecl GetStyleKind(int nID) {
		const int nKind = nID / 10000;
		return IsFace(nKind) ? kFaceStyle : IsHair(nKind) ? kHairStyle : kSkinStyle;
	}

	bool Write(DWORD dwAddress, const void* pCode, size_t nSize) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, nSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pCode, nSize);
		VirtualProtect((void*)dwAddress, nSize, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, nSize);
		return true;
	}

	// Nothing is changed unless all of the code is where it should be
	bool CheckClient() {
		const AvatarAddresses& a = Addresses();
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		struct CodeCheck {
			DWORD dwAddress;
			size_t nSize;
			BYTE code[kStyleKindSize];
		};
		const CodeCheck codes113[] = {
			{ 0x006042A2, 9, { 0x99, 0xB9, 0x10, 0x27, 0x00, 0x00, 0xF7, 0xF9, 0x6A } },
			{ a.dwKindSwitch, 13, { 0x83, 0xF8, 0x02, 0x74, 0x68, 0x83, 0xF8, 0x03, 0x74, 0x36, 0x83, 0xF8, 0x64 } },
			{ a.dwFacePath, 8, { 0x8D, 0x45, 0xE4, 0x68, 0x4F, 0x07, 0x00, 0x00 } },
			{ a.dwHairPath, 8, { 0x8D, 0x45, 0xE8, 0x68, 0x50, 0x07, 0x00, 0x00 } },
			{ a.dwStyleKind, kStyleKindSize, { 0x99, 0xB9, 0x10, 0x27, 0x00, 0x00, 0xF7, 0xF9, 0x83, 0xF8, 0x02, 0x75, 0x04, 0x33, 0xC0, 0xEB, 0x0B,
				0x33, 0xC9, 0x83, 0xF8, 0x03, 0x0F, 0x95, 0xC1, 0x41, 0x8B, 0xC1 } },
			{ a.dwLastCharacterKind - 6, 13, { 0xF7, 0xFF, 0x8B, 0xF8, 0x83, 0xFF, 0x03, 0x0F, 0x8E, 0x8C, 0x07, 0x00, 0x00 } },
			{ a.dwGetObjectCall, 3, { 0xFF, 0x51, 0x1C } },
		};
		// The switch jumps are near instead of short in TMS121, and the string ids differ
		const CodeCheck codes121[] = {
			{ 0x006768C6, 9, { 0x99, 0xB9, 0x10, 0x27, 0x00, 0x00, 0xF7, 0xF9, 0x6A } },
			{ a.dwKindSwitch, 21, { 0x83, 0xF8, 0x02, 0x0F, 0x84, 0xC3, 0x00, 0x00, 0x00, 0x83, 0xF8, 0x03, 0x0F, 0x84, 0x88, 0x00, 0x00, 0x00, 0x83, 0xF8, 0x64 } },
			{ a.dwFacePath, 8, { 0x8D, 0x45, 0xE4, 0x68, 0x43, 0x07, 0x00, 0x00 } },
			{ a.dwHairPath, 8, { 0x8D, 0x45, 0xE8, 0x68, 0x44, 0x07, 0x00, 0x00 } },
			{ a.dwStyleKind, kStyleKindSize, { 0x99, 0xB9, 0x10, 0x27, 0x00, 0x00, 0xF7, 0xF9, 0x83, 0xF8, 0x02, 0x75, 0x04, 0x33, 0xC0, 0xEB, 0x0B,
				0x33, 0xC9, 0x83, 0xF8, 0x03, 0x0F, 0x95, 0xC1, 0x41, 0x8B, 0xC1 } },
			{ a.dwLastCharacterKind - 6, 13, { 0xF7, 0xFF, 0x8B, 0xF8, 0x83, 0xFF, 0x03, 0x0F, 0x8E, 0xA5, 0x07, 0x00, 0x00 } },
			{ a.dwGetObjectCall, 3, { 0xFF, 0x51, 0x1C } },
		};
		const CodeCheck* codes = bIs121 ? codes121 : codes113;
		const size_t nCodes = bIs121 ? _countof(codes121) : _countof(codes113);
		for (size_t i = 0; i < nCodes; i++) {
			if (memcmp((const void*)codes[i].dwAddress, codes[i].code, codes[i].nSize) != 0) {
				return false;
			}
		}
		return true;
	}
}

namespace AvatarPath {
	bool Hook() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the code that finds hairs and faces");
			return false;
		}
		const AvatarAddresses& a = Addresses();
		void* pKindHook = ClientVersion::Get() == ClientVersion::Id::V121 ? (void*)KindSwitch_Hook121 : (void*)KindSwitch_Hook;
		BYTE jump[5] = { 0xE9 };
		*(DWORD*)(jump + 1) = (DWORD)pKindHook - (a.dwKindSwitch + sizeof(jump));

		// push eax; call GetStyleKind; add esp, 4
		BYTE style[kStyleKindSize] = { 0x50, 0xE8, 0, 0, 0, 0, 0x83, 0xC4, 0x04 };
		*(DWORD*)(style + 2) = (DWORD)GetStyleKind - (a.dwStyleKind + 6);
		memset(style + 9, 0x90, sizeof(style) - 9);

		const BYTE lastKind = kLastKind;
		// The path first: the others would lead to ids that the client still can't find
		return Write(a.dwKindSwitch, jump, sizeof(jump)) && Write(a.dwStyleKind, style, sizeof(style)) && Write(a.dwLastCharacterKind, &lastKind, sizeof(lastKind));
	}
}
