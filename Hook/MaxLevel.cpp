#include "pch.h"
#include "MaxLevel.h"
#include "Resources/ClientVersion.h"

namespace {
	const int kLimit = 999; // server.MaxLevel.MAX of Frija-v113 must be the same. The status bar has space for three digits
	const int kMaxByte = 255;

	// LevelTail.java of Frija-v113 writes the real level behind the last field of a packet, because the field has 8 bits:
	// int level, int mark. In changed stats the tail of MaxHp can follow it. Both sides must keep the same format
	const DWORD kTailMark = 0xC84C564C;
	const DWORD kHpTailMark = 0xC8504D50; // MaxHp
	const size_t kHpTailSize = 20;
	struct Tail {
		int nLevel;
		DWORD dwMark;
	};
	// All stats of a character come several times in one packet, so they can't have a tail. There the level is a short in the
	// last 2 bytes of the name, which has 15 bytes and ends before them. The level field is 34 bytes behind the name
	const size_t kNameLevelDistance = 36;
	const size_t kPacketBufferOffset = 0x8; // CInPacket
	const size_t kPacketLengthOffset = 0xC;
	const size_t kPacketReadOffset = 0x14;

	// BYTE __cdecl (const void* pData, DWORD dwChecksum), throws if it doesn't match (set in Raise())
	static BYTE(__cdecl* _ReadByte)(const BYTE* pData, DWORD dwChecksum) = nullptr;
	// DWORD __fastcall (BYTE nValue, void* pData), returns the checksum (set in Raise())
	static DWORD(__fastcall* WriteByte)(BYTE nValue, void* pData) = nullptr;
	// BYTE __thiscall CInPacket::Decode1() (set in Raise())
	static BYTE(__thiscall* CInPacket__Decode1)(void* ecx) = nullptr;

	const size_t kLevelOffset = 0x35; // GW_CharacterStat: 2 bytes of data and 4 bytes of checksum
	const size_t kLevelChecksumOffset = 0x37;

	// A level above 255 is stored as its low byte in the format of the client, with this added to the checksum for every 256.
	// The client's own function would end the game because of the checksum, so it is hooked
	const DWORD kHighStep = 0x010001F3;

	DWORD GetChecksum(const BYTE* pData) {
		return _rotr(pData[0] ^ 0xBAADF00D, 5) + pData[1];
	}

	int __cdecl ReadLevel(const BYTE* pData, DWORD dwChecksum) {
		const int nLow = pData[0] ^ pData[1];
		const DWORD dwExtra = dwChecksum - GetChecksum(pData);
		if (dwExtra == 0) {
			return nLow;
		}
		if (dwExtra % kHighStep == 0 && dwExtra / kHighStep <= (kLimit >> 8)) {
			return (int)(dwExtra / kHighStep) << 8 | nLow;
		}
		return _ReadByte(pData, dwChecksum); // Throws, the same as for every other changed value
	}

	// The client uses only 8 bits of the result. Everything that isn't in kPatches only compares the level with a requirement,
	// so 255 is right for every higher level. The other values in this format are never above 255
	int __cdecl ReadByte_Hook(const BYTE* pData, DWORD dwChecksum) {
		return min(ReadLevel(pData, dwChecksum), kMaxByte);
	}

	DWORD __fastcall WriteLevel(int nLevel, BYTE* pData) {
		return WriteByte((BYTE)nLevel, pData) + (DWORD)(nLevel >> 8) * kHighStep;
	}

	int __fastcall GetLevel(const BYTE* pStat) {
		return ReadLevel(pStat + kLevelOffset, *(const DWORD*)(pStat + kLevelChecksumOffset));
	}

	bool IsHigh(int nLevel) {
		return nLevel > kMaxByte && nLevel <= kLimit;
	}

	int __fastcall DecodeStatLevel(void* iPacket) {
		const BYTE* pBuffer = *(const BYTE* const*)((const BYTE*)iPacket + kPacketBufferOffset);
		const DWORD dwRead = *(const DWORD*)((const BYTE*)iPacket + kPacketReadOffset);
		const int nLevel = CInPacket__Decode1(iPacket);
		if (nLevel != kMaxByte || dwRead < kNameLevelDistance) {
			return nLevel;
		}
		const int nReal = *(const WORD*)(pBuffer + dwRead - kNameLevelDistance);
		return IsHigh(nReal) ? nReal : nLevel;
	}

	int __fastcall DecodeTailLevel(void* iPacket) {
		const int nLevel = CInPacket__Decode1(iPacket);
		const BYTE* pBuffer = *(const BYTE* const*)((const BYTE*)iPacket + kPacketBufferOffset);
		const DWORD dwLength = *(const WORD*)((const BYTE*)iPacket + kPacketLengthOffset);
		const DWORD dwRead = *(const DWORD*)((const BYTE*)iPacket + kPacketReadOffset);
		if (nLevel != kMaxByte || dwRead > dwLength) {
			return nLevel;
		}
		size_t uLeft = dwLength - dwRead;
		const BYTE* pEnd = pBuffer + dwLength;
		if (uLeft >= kHpTailSize && *(const DWORD*)(pEnd - sizeof(DWORD)) == kHpTailMark) {
			uLeft -= kHpTailSize;
			pEnd -= kHpTailSize;
		}
		if (uLeft < sizeof(Tail)) {
			return nLevel;
		}
		const Tail* pTail = (const Tail*)(pEnd - sizeof(Tail));
		return pTail->dwMark == kTailMark && IsHigh(pTail->nLevel) ? pTail->nLevel : nLevel;
	}

	// The level field is read and written in the same functions as HP/MP in both versions (see MaxHp), only the sites move
	struct CallSite {
		DWORD dwCall;
		DWORD dwOriginal;
		const void* pTarget;
	};
	const CallSite kCalls113[] = {
		// All stats of a character
		{ 0x004F044D, 0x004066C9, DecodeStatLevel },
		{ 0x004F0457, 0x004F597F, WriteLevel },
		// Changed stats
		{ 0x004F0932, 0x004066C9, DecodeTailLevel },
		{ 0x004F093C, 0x004F597F, WriteLevel },
		// Character window
		{ 0x00A3FD24, 0x004066C9, DecodeTailLevel },
		// A text with the level
		{ 0x0063C118, 0x004F5939, ReadLevel },
		// Start of the stats with equipment and buffs
		{ 0x007843C6, 0x004F5939, ReadLevel },
		// Stat window
		{ 0x008D5777, 0x004F5939, ReadLevel },
		// Status bar
		{ 0x008E8EB4, 0x008E8FDE, GetLevel },
		// Character selection
		{ 0x009CB942, 0x004F5939, ReadLevel },
		{ 0x009C0503, 0x008E8FDE, GetLevel },
		// Changed stats: before and after, to notice a level up, and the quests that start with the level
		{ 0x00A3C296, 0x004F5939, ReadLevel },
		{ 0x00A3C2F2, 0x004F5939, ReadLevel },
		{ 0x00A3C47A, 0x004F5939, ReadLevel },
		{ 0x00A3C603, 0x004F5939, ReadLevel },
		{ 0x00A3C63B, 0x008E8FDE, GetLevel },
	};
	const CallSite kCalls121[] = {
		// All stats of a character (GW_CharacterStat::Decode)
		{ 0x0051A8DA, 0x00406D64, DecodeStatLevel },
		{ 0x0051A8E4, 0x00521C1E, WriteLevel },
		// Changed stats (GW_CharacterStat::DecodeChangeStat)
		{ 0x0051AE3F, 0x00406D64, DecodeTailLevel },
		{ 0x0051AE49, 0x00521C1E, WriteLevel },
		// Character window (CWvsContext::OnCharacterInfo)
		{ 0x00BBA53D, 0x00406D64, DecodeTailLevel },
		// A text with the level (CUICharDetail::Draw)
		{ 0x006BDD80, 0x0048B6B3, ReadLevel },
		// Start of the stats with equipment and buffs (BasicStat::SetFrom)
		{ 0x0084EC93, 0x0048B6B3, ReadLevel },
		// Stat window
		{ 0x00A051DB, 0x0048B6B3, ReadLevel },
		// Status bar (CUIStatusBar::Draw)
		{ 0x00A1A41A, 0x00A1A544, GetLevel },
		// Character selection
		{ 0x00B29F09, 0x0048B6B3, ReadLevel },
		{ 0x00B1DC7A, 0x00A1A544, GetLevel },
		// Changed stats (CWvsContext::OnStatChanged)
		{ 0x00BB635B, 0x0048B6B3, ReadLevel },
		{ 0x00BB63B7, 0x0048B6B3, ReadLevel },
		{ 0x00BB6400, 0x0048B6B3, ReadLevel },
		{ 0x00BB6613, 0x0048B6B3, ReadLevel },
		{ 0x00BB68E1, 0x00A1A544, GetLevel },
	};

	// The instructions behind these calls that use only 8 bits
	struct BytePatch {
		DWORD dwAddress;
		size_t size;
		BYTE original[9];
		BYTE patch[9];
	};
	const BytePatch kPatches113[] = {
		{ 0x004F0455, 2, { 0x8A, 0xC8 }, { 0x8B, 0xC8 } }, // mov cl, al
		{ 0x004F093A, 2, { 0x8A, 0xC8 }, { 0x8B, 0xC8 } },
		{ 0x0063C11F, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } }, // movzx eax, al
		{ 0x007843CD, 4, { 0x33, 0xC9, 0x8A, 0xC8 }, { 0x0F, 0xB7, 0xC8, 0x90 } }, // xor ecx, ecx; mov cl, al
		{ 0x008D577E, 3, { 0x88, 0x45, 0x0B }, { 0x89, 0x45, 0x08 } }, // mov [ebp + 0Bh], al, nothing else uses [ebp + 8] here
		{ 0x008D5796, 4, { 0x0F, 0xB6, 0x4D, 0x0B }, { 0x8B, 0x4D, 0x08, 0x90 } }, // movzx ecx, byte ptr [ebp + 0Bh]
		{ 0x008E8EB9, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x009CB94C, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x009C0508, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00A3C29E, 3, { 0x0F, 0xB6, 0xF8 }, { 0x0F, 0xB7, 0xF8 } }, // movzx edi, al
		{ 0x00A3C2F7, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00A3C47F, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00A3C609, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00A3C640, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		// Character window: +4C8h is a byte with an unused byte behind it, and the job at +4CAh is written afterwards
		{ 0x00A3FD2B, 3, { 0x88, 0x45, 0xC4 }, { 0x89, 0x45, 0xC4 } }, // mov [ebp - 3Ch], al
		{ 0x00919590, 9, { 0x8A, 0x45, 0x10, 0x88, 0x86, 0xC8, 0x04, 0x00, 0x00 }, // mov al, [ebp + 10h]; mov [esi + 4C8h], al
			{ 0x8B, 0x45, 0x10, 0x89, 0x86, 0xC8, 0x04, 0x00, 0x00 } },
		{ 0x00916868, 7, { 0x0F, 0xB6, 0x8E, 0xC8, 0x04, 0x00, 0x00 }, { 0x0F, 0xB7, 0x8E, 0xC8, 0x04, 0x00, 0x00 } }, // movzx ecx
	};
	const BytePatch kPatches121[] = {
		{ 0x0051A8E2, 2, { 0x8A, 0xC8 }, { 0x8B, 0xC8 } }, // mov cl, al
		{ 0x0051AE47, 2, { 0x8A, 0xC8 }, { 0x8B, 0xC8 } },
		{ 0x006BDD87, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } }, // movzx eax, al
		{ 0x0084EC9A, 4, { 0x33, 0xC9, 0x8A, 0xC8 }, { 0x0F, 0xB7, 0xC8, 0x90 } }, // xor ecx, ecx; mov cl, al
		{ 0x00A051E2, 3, { 0x88, 0x45, 0x0B }, { 0x89, 0x45, 0x08 } }, // mov [ebp + 0Bh], al, nothing else uses [ebp + 8] here
		{ 0x00A051FA, 4, { 0x0F, 0xB6, 0x4D, 0x0B }, { 0x8B, 0x4D, 0x08, 0x90 } }, // movzx ecx, byte ptr [ebp + 0Bh]
		{ 0x00A1A41F, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00B29F13, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00B1DC7F, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00BB6363, 3, { 0x0F, 0xB6, 0xF8 }, { 0x0F, 0xB7, 0xF8 } }, // movzx edi, al
		{ 0x00BB63BC, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00BB6405, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00BB6618, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		{ 0x00BB68E6, 3, { 0x0F, 0xB6, 0xC0 }, { 0x0F, 0xB7, 0xC0 } },
		// Character window
		{ 0x00BBA544, 3, { 0x88, 0x45, 0xC4 }, { 0x89, 0x45, 0xC4 } }, // mov [ebp - 3Ch], al
		{ 0x00A57BA0, 9, { 0x8A, 0x45, 0x10, 0x88, 0x86, 0xA4, 0x0A, 0x00, 0x00 }, // mov al, [ebp + 10h]; mov [esi + 0AA4h], al
			{ 0x8B, 0x45, 0x10, 0x89, 0x86, 0xA4, 0x0A, 0x00, 0x00 } },
		{ 0x00A54E50, 7, { 0x0F, 0xB6, 0x8E, 0xA4, 0x0A, 0x00, 0x00 }, { 0x0F, 0xB7, 0x8E, 0xA4, 0x0A, 0x00, 0x00 } }, // movzx ecx
	};

	struct LevelAddresses {
		DWORD dwReadByte;
		DWORD dwWriteByte;
		DWORD dwDecode1;
		const CallSite* calls;
		size_t nCalls;
		const BytePatch* patches;
		size_t nPatches;
		const DWORD* expLimits;
		size_t nExpLimits;
	};
	const DWORD kExpLimits113[] = { 0x007904AA, 0x00790577, 0x007905B7, 0x00790641, 0x00790CEF };
	const DWORD kExpLimits121[] = { 0x00864B87, 0x00864C54, 0x00864C94, 0x00864D1E, 0x008653DF };
	const LevelAddresses kLevel113 = {
		0x004F5939, 0x004F597F, 0x004066C9,
		kCalls113, _countof(kCalls113), kPatches113, _countof(kPatches113), kExpLimits113, _countof(kExpLimits113),
	};
	const LevelAddresses kLevel121 = {
		0x0048B6B3, 0x00521C1E, 0x00406D64,
		kCalls121, _countof(kCalls121), kPatches121, _countof(kPatches121), kExpLimits121, _countof(kExpLimits121),
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const LevelAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kLevel121 : kLevel113;
	}

	// cmp eax, 200 before the experience of a level is read from the table, in its function and where the compiler inlined it.
	// Above it the client uses 2147483647, but the entry of level 200 itself is 0
	const BYTE kExpCode[] = { 0x3D, 0xC8, 0x00, 0x00, 0x00 };
	const BYTE kLastExpLevel = 199;

	bool WriteMemory(DWORD dwAddress, const void* pData, size_t size) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, size, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memcpy((void*)dwAddress, pData, size);
		VirtualProtect((void*)dwAddress, size, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, size);
		return true;
	}

	bool WriteCall(DWORD dwCall, const void* pTarget) {
		const DWORD dwOffset = (DWORD)pTarget - (dwCall + 5);
		return WriteMemory(dwCall + 1, &dwOffset, sizeof(dwOffset));
	}

	bool IsCall(DWORD dwCall, DWORD dwTarget) {
		return *(const BYTE*)dwCall == 0xE8 && dwCall + 5 + *(const DWORD*)(dwCall + 1) == dwTarget;
	}

	// Nothing is changed unless every place is where it should be
	bool CheckClient() {
		// The start of both functions, up to the constant that GetChecksum uses
		const BYTE readCode[] = { 0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08, 0x0F, 0xB6, 0x01, 0x0F, 0xB6, 0x49, 0x01, 0x53, 0x8A, 0xD8,
			0x35, 0x0D, 0xF0, 0xAD, 0xBA, 0x6A, 0x05 };
		const BYTE writeCode[] = { 0x53, 0x8A, 0xD9, 0x56, 0xB9 };
		const LevelAddresses& a = Addresses();
		if (memcmp((const void*)a.dwReadByte, readCode, sizeof(readCode)) != 0 ||
			memcmp((const void*)a.dwWriteByte, writeCode, sizeof(writeCode)) != 0) {
			return false;
		}
		for (size_t i = 0; i < a.nCalls; i++) {
			if (!IsCall(a.calls[i].dwCall, a.calls[i].dwOriginal)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nPatches; i++) {
			const BytePatch& patch = a.patches[i];
			if (memcmp((const void*)patch.dwAddress, patch.original, patch.size) != 0) {
				return false;
			}
		}
		return true;
	}
}

namespace MaxLevel {
	bool FixExp() {
		const LevelAddresses& a = Addresses();
		for (size_t i = 0; i < a.nExpLimits; i++) {
			const DWORD dwAddress = a.expLimits[i];
			if (memcmp((const void*)dwAddress, kExpCode, sizeof(kExpCode)) != 0) {
				DEBUG(L"Unable to match the experience table of the client");
				return false;
			}
		}
		bool bWritten = true;
		for (size_t i = 0; i < a.nExpLimits; i++) {
			bWritten &= WriteMemory(a.expLimits[i] + 1, &kLastExpLevel, sizeof(kLastExpLevel));
		}
		return bWritten;
	}

	bool Raise() {
		const LevelAddresses& a = Addresses();
		_ReadByte = reinterpret_cast<decltype(_ReadByte)>(a.dwReadByte);
		WriteByte = reinterpret_cast<decltype(WriteByte)>(a.dwWriteByte);
		CInPacket__Decode1 = reinterpret_cast<decltype(CInPacket__Decode1)>(a.dwDecode1);
		if (!CheckClient()) {
			DEBUG(L"Unable to match the level of the client");
			return false;
		}
		// The hook comes first: without it a level above 255 must never be stored
		if (!SHOOK(true, &_ReadByte, ReadByte_Hook)) {
			return false;
		}
		bool bWritten = true;
		for (size_t i = 0; i < a.nPatches; i++) {
			bWritten &= WriteMemory(a.patches[i].dwAddress, a.patches[i].patch, a.patches[i].size);
		}
		for (size_t i = 0; i < a.nCalls; i++) {
			bWritten &= WriteCall(a.calls[i].dwCall, a.calls[i].pTarget);
		}
		return bWritten;
	}
}
