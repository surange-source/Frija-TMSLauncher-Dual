#include "pch.h"
#include "MaxHp.h"
#include "Resources/ClientVersion.h"
#include <intrin.h>

namespace {
	// For HP and MP. PlayerStats.MAX_HP and MAX_MP of Frija-v113 must be the same. More digits don't fit the status bar,
	// and from 7 million on the client's own multiplications with HP would overflow
	const int kLimit = 999999;
	const int kMinHp = 50; // The client never lowers the max HP and max MP below it
	const int kMinMp = 5;

	// HpTail.java of Frija-v113 writes the real values behind the last field of a packet, because the fields have 16 bits:
	// int HP, int max HP, int MP, int max MP, int mark. Both sides must keep the same format. Without it the fields are used
	const DWORD kTailMark = 0xC8504D50;
	struct Tail {
		int nHp;
		int nMaxHp;
		int nMp;
		int nMaxMp;
		DWORD dwMark;
	};
	const size_t kPacketBufferOffset = 0x8; // CInPacket
	const size_t kPacketLengthOffset = 0xC;
	const size_t kPacketReadOffset = 0x14;

	// GW_CharacterStat: 4 bytes of data and 4 bytes of checksum for each value
	const size_t kMaxHpOffset = 0x6B;
	const size_t kMaxMpOffset = 0x7B;

	// The client addresses that differ per version; the code below is shared. The helper functions
	// have the same signatures in both versions, only their addresses move.
	struct MaxHpAddresses {
		DWORD dwReadShort; // short __cdecl (const void* pData, DWORD dwChecksum), throws if it doesn't match
		DWORD dwWriteShort; // DWORD __fastcall (short nValue, void* pData), returns the checksum
		DWORD dwWriteInt; // The same for an integer
		DWORD dwDecode2; // short __thiscall CInPacket::Decode2()
	};
	// Set in Raise()
	static short(__cdecl* ReadShort)(const void* pData, DWORD dwChecksum) = nullptr;
	static DWORD(__fastcall* WriteInt)(int nValue, void* pData) = nullptr;
	static short(__thiscall* CInPacket__Decode2)(void* ecx) = nullptr;

	// Every read of HP, MP and their maximum, and the instruction behind it that uses only 16 bits of the result
	struct ReadPatch {
		DWORD dwCall;
		DWORD dwUse; // 0 if all 32 bits are used, or 16 are enough
		size_t size;
		BYTE original[4];
		BYTE patch[4];
	};
	const ReadPatch kReads113[] = {
		// HP
		{ 0x00487727, 0x0048772C, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } }, // test ax, ax
		{ 0x004F021A }, // Both encode it as a short
		{ 0x004F0778 },
		{ 0x0056FD13, 0x0056FD18, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } }, // movsx eax, ax
		{ 0x0056FD48, 0x0056FD4D, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x0076E012, 0x0076E017, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } }, // movsx ecx, ax
		{ 0x0076E0F5, 0x0076E0FA, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x0076E2FA }, // HP that a skill costs
		{ 0x007906A4, 0x007906AC, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x007A91AF, 0x007A91B4, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x007A91FE, 0x007A9251, 3, { 0x0F, 0xBF, 0xCF }, { 0x8B, 0xCF, 0x90 } }, // movsx ecx, di
		{ 0x008D593D, 0x008D5960, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } }, // Stat window. movsx ecx, [ebp - 24h]
		{ 0x008E8F6B, 0x008E8F7D, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } }, // Status bar
		{ 0x00936BC6, 0x00936BE2, 4, { 0x0F, 0xBF, 0x45, 0xE0 }, { 0x8B, 0x45, 0xE0, 0x90 } },
		{ 0x00964DF3, 0x00964DF8, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x00969BBF, 0x00969BD4, 3, { 0x66, 0x3B, 0xF3 }, { 0x3B, 0xF3, 0x90 } }, // cmp si, bx
		{ 0x00969C64, 0x00969C69, 3, { 0x66, 0x3B, 0xC3 }, { 0x3B, 0xC3, 0x90 } }, // cmp ax, bx
		{ 0x0097670F, 0x00976716, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x0097A0BF }, // Automatic potion of the pet, see kPetUses
		{ 0x00986C4E, 0x00986C56, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x00989E72, 0x00989E8F, 3, { 0x0F, 0xBF, 0xC7 }, { 0x8B, 0xC7, 0x90 } }, // movsx eax, di
		{ 0x00A1F352, 0x00A1F357, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00A1F37B, 0x00A1F380, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x00A1F54D, 0x00A1F552, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00A45D8B, 0x00A45DD1, 4, { 0x0F, 0xBF, 0x4D, 0xEC }, { 0x8B, 0x4D, 0xEC, 0x90 } },
		{ 0x00A45E11, 0x00A45E56, 3, { 0x0F, 0xBF, 0xCF }, { 0x8B, 0xCF, 0x90 } },
		// Max HP without equipment and buffs
		{ 0x004F0230 }, // Both encode it as a short
		{ 0x004F0794 },
		{ 0x004F0B81, 0x004F0BFB, 4, { 0x0F, 0xBF, 0x4D, 0xD8 }, { 0x8B, 0x4D, 0xD8, 0x90 } },
		{ 0x00784494, 0x0078449B, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } }, // Start of the total
		{ 0x007906B8 }, // Full HP after a level up
		{ 0x008DB56E, 0x008DB5C8, 3, { 0x0F, 0xBF, 0xCB }, { 0x8B, 0xCB, 0x90 } }, // Stat window, until the end
		{ 0x008DB79F, 0x008DB7FA, 4, { 0x0F, 0xBF, 0x4D, 0xEC }, { 0x8B, 0x4D, 0xEC, 0x90 } },
		{ 0x008DC0C5, 0x008DC125, 4, { 0x0F, 0xBF, 0x4D, 0xE0 }, { 0x8B, 0x4D, 0xE0, 0x90 } },
		{ 0x008DD11D, 0x008DD175, 4, { 0x0F, 0xBF, 0x4D, 0xE0 }, { 0x8B, 0x4D, 0xE0, 0x90 } },
		{ 0x008DD5F8, 0x008DD653, 4, { 0x0F, 0xBF, 0x4D, 0xD4 }, { 0x8B, 0x4D, 0xD4, 0x90 } },
		{ 0x008DDCB2, 0x008DBAC9, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		// MP
		{ 0x004F0246 }, // Both encode it as a short
		{ 0x004F07B0 },
		{ 0x0076E118, 0x0076E11D, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x0076E317 }, // MP that a skill costs
		{ 0x008D5A38, 0x008D5A5B, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } }, // Stat window
		{ 0x008E8F48, 0x008E8F70, 4, { 0x0F, 0xBF, 0x4D, 0xE0 }, { 0x8B, 0x4D, 0xE0, 0x90 } }, // Status bar
		{ 0x0096579A, 0x009657BF, 3, { 0x0F, 0xBF, 0xCE }, { 0x8B, 0xCE, 0x90 } }, // movsx ecx, si
		{ 0x0096810B, 0x00968110, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x009777FF, 0x00977815, 3, { 0x0F, 0xBF, 0xC9 }, { 0x90, 0x90, 0x90 } }, // Magic guard. movsx ecx, cx
		{ 0x0097A30B, 0x0097A327, 4, { 0x0F, 0xBF, 0x45, 0xF0 }, { 0x8B, 0x45, 0xF0, 0x90 } }, // Automatic potion of the pet
		{ 0x00986C60, 0x00986C72, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		{ 0x00A1F578, 0x00A1F57D, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
		// Max MP without equipment and buffs
		{ 0x004F025C }, // Both encode it as a short
		{ 0x004F07CC },
		{ 0x004F0B72, 0x004F0BF6, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } },
		{ 0x007844B0, 0x007844B7, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } }, // Start of the total
		{ 0x007906D2 }, // Full MP after a level up
		{ 0x008DB5ED, 0x008DB609, 3, { 0x0F, 0xBF, 0xCB }, { 0x8B, 0xCB, 0x90 } }, // Stat window, until the end
		{ 0x008DB820, 0x008DB87C, 4, { 0x0F, 0xBF, 0x4D, 0xEC }, { 0x8B, 0x4D, 0xEC, 0x90 } },
		{ 0x008DC01A, 0x008DC037, 4, { 0x0F, 0xBF, 0x4D, 0x08 }, { 0x8B, 0x4D, 0x08, 0x90 } },
		{ 0x008DD006, 0x008DD05E, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } },
		{ 0x008DD55D, 0x008DD57A, 4, { 0x0F, 0xBF, 0x4D, 0xD0 }, { 0x8B, 0x4D, 0xD0, 0x90 } },
		{ 0x008DDCC1, 0x008DBB73, 3, { 0x0F, 0xBF, 0xC0 }, { 0x90, 0x90, 0x90 } },
	};

	const ReadPatch kReads121[] = {
		{ 0x0051A66E },
		{ 0x0051A684 },
		{ 0x0051A69A },
		{ 0x0051A6B0 },
		{ 0x0051AC5B },
		{ 0x0051AC77 },
		{ 0x0051AC93 },
		{ 0x0051ACAF },
		{ 0x0051B0F3 },
		{ 0x0051B102 },
		{ 0x005BA209, 0x005BA20E, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x005BA23E, 0x005BA243, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x0082C084, 0x0082C089, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0082C167, 0x0082C16C, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x0082C18A, 0x0082C18F, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x0082C37A },
		{ 0x0082C3A5 },
		{ 0x0084ED61, 0x0084ED68, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084ED7D, 0x0084ED84, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084EEB7, 0x0084EEBC, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084EEE6, 0x0084EEEB, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084EF15, 0x0084EF1A, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084EF44, 0x0084EF49, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084F23D, 0x0084F242, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084F26C, 0x0084F271, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084F29B, 0x0084F2A0, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x0084F2CA, 0x0084F2CF, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00864D81, 0x00864D89, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00864D95 },
		{ 0x00864DAF },
		{ 0x00882E3D, 0x00882E42, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00882E8C },
		{ 0x00A053A1, 0x00A053C4, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } },
		{ 0x00A0549C, 0x00A054BF, 4, { 0x0F, 0xBF, 0x4D, 0xDC }, { 0x8B, 0x4D, 0xDC, 0x90 } },
		{ 0x00A0B72F },
		{ 0x00A0B73F, 0x00A0B744, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00A0B7D0, 0x00A0B7E9, 3, { 0x0F, 0xBF, 0xCB }, { 0x8B, 0xCB, 0x90 } },
		{ 0x00A0B7DB, 0x00A0B7E0, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A0B985 },
		{ 0x00A0B995, 0x00A0B99A, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00A0BA26 },
		{ 0x00A0BA31, 0x00A0BA36, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A0C18F },
		{ 0x00A0C19E },
		{ 0x00A0C290, 0x00A0C2AD, 4, { 0x0F, 0xBF, 0x4D, 0x08 }, { 0x8B, 0x4D, 0x08, 0x90 } },
		{ 0x00A0C29F, 0x00A0C2A4, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A0C33B },
		{ 0x00A0C34D, 0x00A0C352, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00A0D49E },
		{ 0x00A0D4AD, 0x00A0D4B2, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A0D5B5 },
		{ 0x00A0D5C4, 0x00A0D5C9, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00A0DA2D, 0x00A0DA4A, 4, { 0x0F, 0xBF, 0x4D, 0xD0 }, { 0x8B, 0x4D, 0xD0, 0x90 } },
		{ 0x00A0DA3C, 0x00A0DA41, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A0DACD },
		{ 0x00A0DADC, 0x00A0DAE1, 3, { 0x0F, 0xBF, 0xC8 }, { 0x8B, 0xC8, 0x90 } },
		{ 0x00A1A4AE, 0x00A1A4D6, 4, { 0x0F, 0xBF, 0x4D, 0xE0 }, { 0x8B, 0x4D, 0xE0, 0x90 } },
		{ 0x00A1A4D1, 0x00A1A4E3, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00A7614E, 0x00A7616A, 4, { 0x0F, 0xBF, 0x45, 0xE0 }, { 0x8B, 0x45, 0xE0, 0x90 } },
		{ 0x00AAC130, 0x00AAC135, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00AAC2CC, 0x00AAC2D1, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00AACDEF, 0x00AACE16, 3, { 0x0F, 0xBF, 0xCE }, { 0x8B, 0xCE, 0x90 } },
		{ 0x00AB0E4C, 0x00AB0E51, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00AB3602, 0x00AB3617, 3, { 0x66, 0x3B, 0xF3 }, { 0x3B, 0xF3, 0x90 } },
		{ 0x00AB36A7, 0x00AB36AC, 3, { 0x66, 0x3B, 0xC3 }, { 0x3B, 0xC3, 0x90 } },
		{ 0x00AC5AFB, 0x00AC5B02, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00AC6C0B, 0x00AC6C21, 3, { 0x0F, 0xBF, 0xC9 }, { 0x8B, 0xC9, 0x90 } },
		{ 0x00AC9C47, 0x00AC9C62, 4, { 0x0F, 0xBF, 0x45, 0xF0 }, { 0x8B, 0x45, 0xF0, 0x90 } },
		{ 0x00AC9EA3, 0x00AC9EBF, 4, { 0x0F, 0xBF, 0x45, 0xF0 }, { 0x8B, 0x45, 0xF0, 0x90 } },
		{ 0x00ACA451, 0x00ACA456, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00ADA1AB, 0x00ADA1B3, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00ADA1BD, 0x00ADA1D3, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00ADDECD },
		{ 0x00ADDEEA },
		{ 0x00ADEA5C, 0x00ADEA79, 3, { 0x0F, 0xBF, 0xC7 }, { 0x8B, 0xC7, 0x90 } },
		{ 0x00B94D22, 0x00B94D27, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00B94D4B, 0x00B94D50, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00B94F46, 0x00B94F4B, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00B94F71, 0x00B94F76, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00B95106, 0x00B9510B, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00B9525A, 0x00B9525F, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00BC0AC2, 0x00BC0B08, 4, { 0x0F, 0xBF, 0x4D, 0xEC }, { 0x8B, 0x4D, 0xEC, 0x90 } },
		{ 0x00BC0C68, 0x00BC0CB0, 4, { 0x0F, 0xBF, 0x4D, 0xE8 }, { 0x8B, 0x4D, 0xE8, 0x90 } },
		{ 0x004A02A2, 0x004A02A7, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00B9C40F, 0x00B9C414, 3, { 0x66, 0x85, 0xC0 }, { 0x85, 0xC0, 0x90 } },
		{ 0x00B9512F, 0x00B95134, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00B95281, 0x00B95286, 3, { 0x0F, 0xBF, 0xC0 }, { 0x8B, 0xC0, 0x90 } },
		{ 0x00BC0B48 },
		{ 0x00BC0CBC },
	};

	// movsx eax, word ptr [ebp - 10h]. AttackLimit rewrites the code around it and moves it by one byte
	const DWORD kPetUses[] = { 0x0097A0DB, 0x0097A0DA };
	const BYTE kPetOriginal[] = { 0x0F, 0xBF, 0x45, 0xF0 };
	const BYTE kPetPatch[] = { 0x8B, 0x45, 0xF0, 0x90 };

	const DWORD kWrites113[] = {
		// HP
		0x004F04CF, // All stats of a character
		0x004F09D8, // Changed stats
		0x0076E308, // HP that a skill costs
		0x0077BD96, // Entering a map
		0x007906C3, // Full HP after a level up
		0x0098706C, // Back to the old HP if a skill isn't used after all
		// Max HP
		0x004F04E3,
		0x004F09F2,
		// MP, in the same order
		0x004F04F7,
		0x004F0A0C,
		0x0076E325,
		0x007906DE,
		0x0098707A,
		// Max MP
		0x004F050B,
		0x004F0A26,
	};

	const DWORD kWrites121[] = {
		// HP, max HP, MP, max MP of GW_CharacterStat::Decode
		0x0051A95E, 0x0051A972, 0x0051A986, 0x0051A99A,
		// The same of GW_CharacterStat::DecodeChangeStat
		0x0051AEE5, 0x0051AEFF, 0x0051AF19, 0x0051AF33,
		// HP and MP a skill costs (CSkillInfo::CheckConsumeForActiveSkill)
		0x0082C388, 0x0082C3B3,
		// HP when entering a map (CStage::OnSetField)
		0x00843C5F,
		// Full HP and MP after a level up
		0x00864DA0, 0x00864DBB,
		// Back to the old HP and MP if a skill isn't used after all (CUserLocal::DoActiveSkill)
		0x00ADB857, 0x00ADB865,
		// HP and MP consumed by a pet skill (CUserLocal::DoActiveSkill_StatChange_ByPet)
		0x00ADDEDB, 0x00ADDEF8,
	};

	// Total max HP and MP with equipment and buffs. The client limits them to 30000 after the percentage, so the limit
	// moves there
	const DWORD kTotalWrites113[] = { 0x00784864, 0x0078488E };
	const DWORD kTotalWrites121[] = { 0x0084F7A3, 0x0084F826 };
	const DWORD kTotalLimit113 = 0x0078489F;
	const BYTE kTotalCode113[] = {
		0xBB, 0x30, 0x75, 0x00, 0x00, // mov ebx, 30000
		0x3B, 0xC3, 0x59, 0x59, // cmp eax, ebx; pop ecx; pop ecx
		0x7E, 0x0D, // jle
	};
	const DWORD kTotalMpLimit113 = 0x007848C3;
	// TMS121: the same total calculation in BasicStat::SetFrom, with a shorter capped-write block (jle +0x0C)
	const DWORD kTotalLimit121 = 0x0084F837;
	const BYTE kTotalCode121[] = {
		0xBB, 0x30, 0x75, 0x00, 0x00, // mov ebx, 30000
		0x3B, 0xC3, 0x59, 0x59, // cmp eax, ebx; pop ecx; pop ecx
		0x7E, 0x0C, // jle
	};
	const DWORD kTotalMpLimit121 = 0x0084F85A;
	const size_t kTotalJump = 9;
	const size_t kTotalMpCode = 5; // The same code for MP, without the mov
	const BYTE kJmp = 0xEB;

	// More max HP or MP with a level or an ability point, calculated by the client itself
	const DWORD kAddHp113 = 0x00790C05;
	const DWORD kAddHpEnd113 = 0x00790C4C;
	const BYTE kAddHpCode113[] = {
		0x8B, 0x45, 0x08, 0xFF, 0x70, 0x6F, // mov eax, [ebp + 8]; push [eax + 6Fh]
		0x8D, 0x78, 0x6B, 0x57, // lea edi, [eax + 6Bh]; push edi
		0xE8, 0xA7, 0x48, 0xCE, 0xFF, // call kReadShort
		0x66, 0x3B, 0xC6, 0x59, 0x59, 0x7D, 0x31, // cmp ax, si; pop ecx; pop ecx; jge kAddHpEnd
	};
	const DWORD kAddMp113 = 0x00790C52;
	const DWORD kAddMpEnd113 = 0x00790C99;
	const BYTE kAddMpCode113[] = {
		0x8B, 0x45, 0x08, 0xFF, 0x70, 0x7F, // mov eax, [ebp + 8]; push [eax + 7Fh]
		0x8D, 0x78, 0x7B, 0x57, // lea edi, [eax + 7Bh]; push edi
		0xE8, 0x5A, 0x48, 0xCE, 0xFF, // call kReadShort
		0x66, 0x3B, 0xC6, 0x59, 0x59, 0x7D, 0x31, // cmp ax, si; pop ecx; pop ecx; jge kAddMpEnd
	};
	// The same blocks in TMS121, in the level-up function at 0x00864E89 (the call rel32s differ)
	const DWORD kAddHp121 = 0x008652F5;
	const DWORD kAddHpEnd121 = 0x0086533C;
	const BYTE kAddHpCode121[] = {
		0x8B, 0x45, 0x08, 0xFF, 0x70, 0x6F, // mov eax, [ebp + 8]; push [eax + 6Fh]
		0x8D, 0x78, 0x6B, 0x57, // lea edi, [eax + 6Bh]; push edi
		0xE8, 0x2F, 0x64, 0xC2, 0xFF, // call kReadShort
		0x66, 0x3B, 0xC6, 0x59, 0x59, 0x7D, 0x31, // cmp ax, si; pop ecx; pop ecx; jge kAddHpEnd
	};
	const DWORD kAddMp121 = 0x00865342;
	const DWORD kAddMpEnd121 = 0x00865389;
	const BYTE kAddMpCode121[] = {
		0x8B, 0x45, 0x08, 0xFF, 0x70, 0x7F, // mov eax, [ebp + 8]; push [eax + 7Fh]
		0x8D, 0x78, 0x7B, 0x57, // lea edi, [eax + 7Bh]; push edi
		0xE8, 0xE2, 0x63, 0xC2, 0xFF, // call kReadShort
		0x66, 0x3B, 0xC6, 0x59, 0x59, 0x7D, 0x31, // cmp ax, si; pop ecx; pop ecx; jge kAddMpEnd
	};

	// The buttons for more max HP and MP in the stat window. cmp eax, 30000
	const DWORD kButtonLimits113[] = { 0x008DCCA8, 0x008DCD3C };
	const DWORD kButtonLimits121[] = { 0x00A0D0FD, 0x00A0D192 };
	const BYTE kButtonCode[] = { 0x3D, 0x30, 0x75, 0x00, 0x00 };

	static const DWORD dwKey = (DWORD)__rdtsc();

	DWORD GetChecksum(DWORD dwData) {
		return _rotl(dwData * 0x9E3779B1, 13) ^ ~dwKey;
	}

	// The client copies data and checksum as they are, so a value can't depend on its address
	DWORD __fastcall WriteValue(int nValue, DWORD* pData) {
		*pData = (DWORD)nValue ^ dwKey;
		return GetChecksum(*pData);
	}

	int __cdecl ReadValue(const DWORD* pData, DWORD dwChecksum) {
		const DWORD dwData = *pData;
		if (GetChecksum(dwData) != dwChecksum) {
			return ReadShort(pData, dwChecksum); // Throws, the same as for every other changed value
		}
		return (int)(dwData ^ dwKey);
	}

	const Tail* GetTail(void* iPacket) {
		const BYTE* pPacket = (const BYTE*)iPacket;
		const BYTE* pBuffer = *(const BYTE* const*)(pPacket + kPacketBufferOffset);
		const DWORD dwLength = *(const WORD*)(pPacket + kPacketLengthOffset);
		const DWORD dwRead = *(const DWORD*)(pPacket + kPacketReadOffset);
		if (pBuffer == nullptr || dwRead > dwLength || dwLength - dwRead < sizeof(Tail)) {
			return nullptr;
		}
		const Tail* pTail = (const Tail*)(pBuffer + dwLength - sizeof(Tail));
		return pTail->dwMark == kTailMark ? pTail : nullptr;
	}

	int Select(int nValue, int nReal) {
		return nReal <= 0 ? nValue : min(nReal, kLimit);
	}

	template <int Tail::* pValue>
	int __fastcall DecodeValue(void* iPacket) {
		const int nValue = CInPacket__Decode2(iPacket);
		const Tail* pTail = GetTail(iPacket);
		return pTail == nullptr ? nValue : Select(nValue, pTail->*pValue);
	}

	struct DecodePatch {
		DWORD dwCall;
		int(__fastcall* pDecode)(void* iPacket);
	};
	const DecodePatch kDecodes113[] = {
		// All stats of a character
		{ 0x004F04C5, DecodeValue<&Tail::nHp> },
		{ 0x004F04D9, DecodeValue<&Tail::nMaxHp> },
		{ 0x004F04ED, DecodeValue<&Tail::nMp> },
		{ 0x004F0501, DecodeValue<&Tail::nMaxMp> },
		// Changed stats
		{ 0x004F09CE, DecodeValue<&Tail::nHp> },
		{ 0x004F09E8, DecodeValue<&Tail::nMaxHp> },
		{ 0x004F0A02, DecodeValue<&Tail::nMp> },
		{ 0x004F0A1C, DecodeValue<&Tail::nMaxMp> },
		// Entering a map
		{ 0x0077BD8C, DecodeValue<&Tail::nHp> },
	};
	const DecodePatch kDecodes121[] = {
		// GW_CharacterStat::Decode
		{ 0x0051A954, DecodeValue<&Tail::nHp> },
		{ 0x0051A968, DecodeValue<&Tail::nMaxHp> },
		{ 0x0051A97C, DecodeValue<&Tail::nMp> },
		{ 0x0051A990, DecodeValue<&Tail::nMaxMp> },
		// GW_CharacterStat::DecodeChangeStat
		{ 0x0051AEDB, DecodeValue<&Tail::nHp> },
		{ 0x0051AEF5, DecodeValue<&Tail::nMaxHp> },
		{ 0x0051AF0F, DecodeValue<&Tail::nMp> },
		{ 0x0051AF29, DecodeValue<&Tail::nMaxMp> },
		// Entering a map (CStage::OnSetField)
		{ 0x00843C55, DecodeValue<&Tail::nHp> },
	};

	DWORD __fastcall WriteTotal(int nValue, void* pData) {
		return WriteInt(min(nValue, kLimit), pData);
	}

	template <size_t uOffset, int nMin>
	BOOL __stdcall AddMax(BYTE* pStat, int nDelta) {
		DWORD* pData = (DWORD*)(pStat + uOffset);
		const int nMax = ReadValue(pData, pData[1]);
		if (nMax >= kLimit) {
			return FALSE;
		}
		pData[1] = WriteValue(min(max(nMax + nDelta, nMin), kLimit), pData);
		return TRUE;
	}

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

	bool IsCode(DWORD dwAddress, const void* pCode, size_t size) {
		return memcmp((const void*)dwAddress, pCode, size) == 0;
	}

	DWORD FindPetUse() {
		for (DWORD dwAddress : kPetUses) {
			if (IsCode(dwAddress, kPetOriginal, sizeof(kPetOriginal))) {
				return dwAddress;
			}
		}
		return 0;
	}

	struct FeatureAddresses {
		MaxHpAddresses helpers;
		const ReadPatch* reads;
		size_t nReads;
		const DWORD* writes;
		size_t nWrites;
		const DecodePatch* decodes;
		size_t nDecodes;
		const DWORD* totalWrites;
		size_t nTotalWrites;
		DWORD dwTotalLimit;
		const BYTE* totalCode;
		DWORD dwTotalMpLimit;
		DWORD dwAddHp;
		DWORD dwAddHpEnd;
		const BYTE* addHpCode;
		DWORD dwAddMp;
		DWORD dwAddMpEnd;
		const BYTE* addMpCode;
		const DWORD* buttonLimits;
		size_t nButtons;
		bool bPetUse; // TMS113 only: AttackLimit shifted the movsx there
	};
	const FeatureAddresses& Addresses() {
		static const FeatureAddresses k121 = {
			{ 0x0048B733, 0x00521C8F, 0x004191BF, 0x0042A1BE },
			kReads121, _countof(kReads121),
			kWrites121, _countof(kWrites121),
			kDecodes121, _countof(kDecodes121),
			kTotalWrites121, _countof(kTotalWrites121),
			kTotalLimit121, kTotalCode121, kTotalMpLimit121,
			kAddHp121, kAddHpEnd121, kAddHpCode121,
			kAddMp121, kAddMpEnd121, kAddMpCode121,
			kButtonLimits121, _countof(kButtonLimits121), false,
		};
		static const FeatureAddresses k113 = {
			{ 0x004754BB, 0x004F59B2, 0x00416EEA, 0x004264C5 },
			kReads113, _countof(kReads113),
			kWrites113, _countof(kWrites113),
			kDecodes113, _countof(kDecodes113),
			kTotalWrites113, _countof(kTotalWrites113),
			kTotalLimit113, kTotalCode113, kTotalMpLimit113,
			kAddHp113, kAddHpEnd113, kAddHpCode113,
			kAddMp113, kAddMpEnd113, kAddMpCode113,
			kButtonLimits113, _countof(kButtonLimits113), true,
		};
		return ClientVersion::Get() == ClientVersion::Id::V121 ? k121 : k113;
	}

	// Nothing is changed unless every place is where it should be
	bool CheckClient() {
		const FeatureAddresses& a = Addresses();
		for (size_t i = 0; i < a.nReads; i++) {
			if (!IsCall(a.reads[i].dwCall, a.helpers.dwReadShort) ||
				(a.reads[i].dwUse != 0 && !IsCode(a.reads[i].dwUse, a.reads[i].original, a.reads[i].size))) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nWrites; i++) {
			if (!IsCall(a.writes[i], a.helpers.dwWriteShort)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nDecodes; i++) {
			if (!IsCall(a.decodes[i].dwCall, a.helpers.dwDecode2)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nTotalWrites; i++) {
			if (!IsCall(a.totalWrites[i], a.helpers.dwWriteInt)) {
				return false;
			}
		}
		for (size_t i = 0; i < a.nButtons; i++) {
			if (!IsCode(a.buttonLimits[i], kButtonCode, sizeof(kButtonCode))) {
				return false;
			}
		}
		return IsCode(a.dwTotalLimit, a.totalCode, sizeof(kTotalCode113)) &&
			IsCode(a.dwTotalMpLimit, a.totalCode + kTotalMpCode, sizeof(kTotalCode113) - kTotalMpCode) &&
			IsCode(a.dwAddHp, a.addHpCode, sizeof(kAddHpCode113)) && IsCode(a.dwAddMp, a.addMpCode, sizeof(kAddMpCode113)) &&
			(!a.bPetUse || FindPetUse() != 0);
	}

	bool WriteAdd(DWORD dwAdd, DWORD dwEnd, BYTE bDelta, const void* pAddMax) {
		BYTE code[sizeof(kAddHpCode113)] = {
			0xFF, 0x75, bDelta, // push [ebp + bDelta], the difference
			0xFF, 0x75, 0x08, // push [ebp + 8]
			0xE8, 0, 0, 0, 0, // call pAddMax
			0x85, 0xC0, 0x74, 0x03, // test eax, eax; jz
			0x6A, 0x01, 0x5B, // push 1; pop ebx, the stats have changed
			0xEB, (BYTE)(dwEnd - (dwAdd + 20)), // jmp dwEnd
			0x90, 0x90,
		};
		*(DWORD*)(code + 7) = (DWORD)pAddMax - (dwAdd + 11);
		return WriteMemory(dwAdd, code, sizeof(code));
	}
}

namespace MaxHp {
	bool Raise() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the HP and MP of the client");
			return false;
		}
		const FeatureAddresses& a = Addresses();
		ReadShort = reinterpret_cast<short(__cdecl*)(const void* pData, DWORD dwChecksum)>(a.helpers.dwReadShort);
		WriteInt = reinterpret_cast<DWORD(__fastcall*)(int nValue, void* pData)>(a.helpers.dwWriteInt);
		CInPacket__Decode2 = reinterpret_cast<short(__thiscall*)(void* ecx)>(a.helpers.dwDecode2);
		// No player exists yet, so nothing is stored in the old format. Every place has to change, a part of them is useless
		bool bWritten = !a.bPetUse || WriteMemory(FindPetUse(), kPetPatch, sizeof(kPetPatch));
		for (size_t i = 0; i < a.nReads; i++) {
			bWritten &= WriteCall(a.reads[i].dwCall, ReadValue);
			if (a.reads[i].dwUse != 0) {
				bWritten &= WriteMemory(a.reads[i].dwUse, a.reads[i].patch, a.reads[i].size);
			}
		}
		for (size_t i = 0; i < a.nWrites; i++) {
			bWritten &= WriteCall(a.writes[i], WriteValue);
		}
		for (size_t i = 0; i < a.nDecodes; i++) {
			bWritten &= WriteCall(a.decodes[i].dwCall, a.decodes[i].pDecode);
		}
		for (size_t i = 0; i < a.nTotalWrites; i++) {
			bWritten &= WriteCall(a.totalWrites[i], WriteTotal);
		}
		bWritten &= WriteMemory(a.dwTotalLimit + kTotalJump, &kJmp, sizeof(kJmp));
		bWritten &= WriteMemory(a.dwTotalMpLimit + kTotalJump - kTotalMpCode, &kJmp, sizeof(kJmp));
		bWritten &= WriteAdd(a.dwAddHp, a.dwAddHpEnd, 0xF8, AddMax<kMaxHpOffset, kMinHp>);
		bWritten &= WriteAdd(a.dwAddMp, a.dwAddMpEnd, 0xF4, AddMax<kMaxMpOffset, kMinMp>);
		for (size_t i = 0; i < a.nButtons; i++) {
			bWritten &= WriteMemory(a.buttonLimits[i] + 1, &kLimit, sizeof(kLimit));
		}
		return bWritten;
	}
}
