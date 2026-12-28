#include "pch.h"
#include "ItemPath.h"
#include "ResMan.h"
#include "Resources/ClientVersion.h"

#include <unordered_map>

namespace {
	// Newer clients split an image of too many items by the fifth digit and then the sixth, so the deepest image
	// that holds the item is the right one. Up to 0301.img, the only one of TMS113, which also works when merged
	const size_t kLongestPrefix = 6;
	const size_t kShortestPrefix = 4;

	// ZXString<unsigned short>::Format(ZXString<unsigned short> *this, const wchar_t *sFormat, ...), set in Hook()
	static void* (__cdecl* ZXString__Format)(void* pString, const wchar_t* sFormat, ...);

	// In CItemInfo::GetItemInfo, Item/%s/%04d.img for Consume, Install and Etc. The id is in ebx in both versions.
	// The same in the other getter of item data. The id is at [ebp+8] there.
	// In CUser::SetActivePortableChair, the paths of effect and effect2 with 0301.img or 0302.img written in them
	struct ItemPathAddresses {
		DWORD dwFormat;
		DWORD dwItemInfoCall;
		DWORD dwItemDataCall;
		DWORD dwChairCalls[4];
	};
	const ItemPathAddresses kItemPath113 = {
		0x0041715A, 0x0060ED32, 0x0060F79A, { 0x009568BB, 0x009568ED, 0x00956A1A, 0x00956A4C },
	};
	const ItemPathAddresses kItemPath121 = {
		0x0041942F, 0x0068485D, 0x006852DE, { 0x00A9AF69, 0x00A9AFA7, 0x00A9AFF8, 0x00A9B02D },
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const ItemPathAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kItemPath121 : kItemPath113;
	}

	static std::unordered_map<std::wstring, bool> images; // Path of an image -> it exists
	static std::unordered_map<int, std::wstring> found; // Item id -> its image
	static int nFormatItemID = 0;

	bool ImageExists(const std::wstring& sPath) {
		auto it = images.find(sPath);
		if (it == images.end()) {
			it = images.emplace(sPath, ResMan::Exists(sPath.c_str())).first;
		}
		return it->second;
	}

	std::wstring Find(const std::wstring& sDirectory, int nItemID) {
		auto it = found.find(nItemID);
		if (it != found.end()) {
			return it->second;
		}
		wchar_t sID[16];
		swprintf_s(sID, L"%08d", nItemID);
		std::wstring sResult = sDirectory + L"/" + std::wstring(sID, kShortestPrefix) + L".img";
		for (size_t nLength = kLongestPrefix; nLength > kShortestPrefix; nLength--) {
			const std::wstring sImage = sDirectory + L"/" + std::wstring(sID, nLength) + L".img";
			if (ImageExists(sImage) && ResMan::Exists((sImage + L"/" + sID).c_str())) {
				sResult = sImage;
				break;
			}
		}
		found.emplace(nItemID, sResult);
		return sResult;
	}

	// Puts the image that holds the item into a path the client formatted, such as Item/Install/0301.img/03015091/effect
	void FixImage(void* pString, int nItemID) {
		const wchar_t* sPath = *reinterpret_cast<const wchar_t**>(pString);
		if (sPath == nullptr || nItemID <= 0) {
			return;
		}
		wchar_t sImage[16];
		swprintf_s(sImage, L"/%04d.img", nItemID / 10000);
		const std::wstring sOld(sPath);
		const size_t nImage = sOld.find(sImage);
		const size_t nEnd = nImage + wcslen(sImage);
		if (nImage == std::wstring::npos || (nEnd < sOld.size() && sOld[nEnd] != L'/')) {
			return;
		}
		const std::wstring sFound = Find(sOld.substr(0, nImage), nItemID);
		if (sFound.size() == nEnd) {
			return; // The image of the first four digits
		}
		const std::wstring sNew = sFound + sOld.substr(nEnd);
		ZXString__Format(pString, L"%s", sNew.c_str());
	}

	void* __cdecl FormatImage(void* pString, const wchar_t* sFormat, const wchar_t* sType, int nPrefix) {
		void* pResult = ZXString__Format(pString, sFormat, sType, nPrefix);
		FixImage(pString, nFormatItemID);
		return pResult;
	}

	__declspec(naked) void ItemInfo_Hook() {
		__asm {
			mov nFormatItemID, ebx
			jmp FormatImage
		}
	}

	__declspec(naked) void ItemData_Hook() {
		__asm {
			mov eax, [ebp + 8]
			mov nFormatItemID, eax
			jmp FormatImage
		}
	}

	void* __cdecl FormatChair(void* pString, const wchar_t* sFormat, int nItemID) {
		void* pResult = ZXString__Format(pString, sFormat, nItemID);
		FixImage(pString, nItemID);
		return pResult;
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

	// Nothing is changed unless all of the code is where it should be
	bool CheckClient() {
		const bool bIs121 = ClientVersion::Get() == ClientVersion::Id::V121;
		const ItemPathAddresses& a = Addresses();
		struct CodeCheck {
			DWORD dwAddress;
			size_t nSize;
			BYTE code[10];
		};
		// CItemInfo::GetItemInfo: mov ebx, [ebp+0Ch]; and before the call: push edi; push type; ...; push eax; lea eax, [ebp+0Ch]
		// The other getter: mov eax, [ebp+8]; cdq before the call
		// CUser::SetActivePortableChair, push id; push eax (the format) before each call
		const CodeCheck codes113[] = {
			{ 0x0060E931, 3, { 0x8B, 0x5D, 0x0C } },
			{ 0x0060ED21, 8, { 0x57, 0xFF, 0x34, 0xB5, 0xFC, 0x30, 0xBF, 0x00 } },
			{ 0x0060F77E, 4, { 0x8B, 0x45, 0x08, 0x99 } },
			{ 0x009568B1, 2, { 0x56, 0x50 } },
			{ 0x009568E3, 2, { 0x56, 0x50 } },
			{ 0x00956A10, 2, { 0x56, 0x50 } },
			{ 0x00956A42, 2, { 0x56, 0x50 } },
		};
		const CodeCheck codes121[] = {
			{ 0x0068445C, 3, { 0x8B, 0x5D, 0x0C } },
			{ 0x0068484C, 8, { 0x57, 0xFF, 0x34, 0xB5, 0xD8, 0x68, 0xDA, 0x00 } },
			{ 0x006852C2, 4, { 0x8B, 0x45, 0x08, 0x99 } },
			{ 0x00A9AF5F, 2, { 0x57, 0x50 } },
			{ 0x00A9AF9D, 2, { 0x57, 0x50 } },
			{ 0x00A9AFEE, 2, { 0x57, 0x50 } },
			{ 0x00A9B023, 2, { 0x57, 0x50 } },
		};
		const CodeCheck* codes = bIs121 ? codes121 : codes113;
		const size_t nCodes = bIs121 ? _countof(codes121) : _countof(codes113);
		for (size_t i = 0; i < nCodes; i++) {
			if (memcmp((const void*)codes[i].dwAddress, codes[i].code, codes[i].nSize) != 0) {
				return false;
			}
		}
		for (DWORD dwCall : a.dwChairCalls) {
			if (!IsCallTo(dwCall, a.dwFormat)) {
				return false;
			}
		}
		return IsCallTo(a.dwItemInfoCall, a.dwFormat) && IsCallTo(a.dwItemDataCall, a.dwFormat);
	}
}

namespace ItemPath {
	bool Hook() {
		const ItemPathAddresses& a = Addresses();
		ZXString__Format = reinterpret_cast<decltype(ZXString__Format)>(a.dwFormat);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the code that finds item images");
			return false;
		}
		bool ok = WriteCall(a.dwItemInfoCall, ItemInfo_Hook) && WriteCall(a.dwItemDataCall, ItemData_Hook);
		for (DWORD dwCall : a.dwChairCalls) {
			ok = ok && WriteCall(dwCall, FormatChair);
		}
		return ok;
	}

	std::wstring FindImage(const std::wstring& sDirectory, int nItemID) {
		return Find(sDirectory, nItemID);
	}
}
