#include "pch.h"
#include "CashShop.h"

#include "Resources/ClientVersion.h"

#include <unordered_set>
#include <vector>

namespace {
	// First entry of the server's hidden list, the same value as HIDDEN_MARK in
	// CashShopItemList.java of Frija-v113. Hidden serials have the top bit set
	const DWORD kHiddenFlag = 0x80000000;
	const DWORD kHiddenMark = kHiddenFlag | 1;

	// CWvsContext, ZArray<ZRef<CS_COMMODITY>> read from Commodity.img. The offsets differ
	// per version (see the SetSaleInfo patterns); CS_COMMODITY gained fields before
	// bOnSale in TMS121, so its offset moved too. Set in HookSaleInfo()
	size_t kOriginalCommodityOffset = 0x342C;
	size_t kCommodityOffset = 0x3430; // The same with the rows of the server, the list of the shop
	size_t kOnSaleOffset = 0x40;
	size_t kClassOffset = 0x44; // The label: 0 new, 1 sale, 2 hot, 3 event, -1 none
	const size_t kSNOffset = 0x0C; // CS_COMMODITY, the same in both versions
	// Calls in CWvsContext::SetSaleInfo, from its start. The same offsets in both versions
	const size_t kRowCountCall = 0xD1; // CInPacket::Decode2, the number of rows
	const size_t kRowSerialCall = 0xF7; // CInPacket::Decode4, the serial at the start of a row
	const size_t kAfterRowsCall = 0x250; // CInPacket::Decode2, the first read after the rows
	// TMS113 CInPacket
	const size_t kPacketBufferOffset = 0x08;
	const size_t kPacketLengthOffset = 0x0C;
	const size_t kPacketPositionOffset = 0x14;

	struct CommodityRef {
		void* pVTable;
		BYTE* pCommodity;
	};

	template <typename T>
	T& Field(void* pObject, size_t offset) {
		return *reinterpret_cast<T*>((BYTE*)pObject + offset);
	}

	// Read the hidden list without moving the packet position, because the client reads it again
	bool PeekHiddenList(void* pPacket, std::unordered_set<DWORD>& hidden) {
		const BYTE* pBuffer = Field<BYTE*>(pPacket, kPacketBufferOffset);
		const size_t length = Field<WORD>(pPacket, kPacketLengthOffset);
		const size_t position = Field<DWORD>(pPacket, kPacketPositionOffset);
		if (pBuffer == nullptr || position > length || length - position < sizeof(DWORD) * 2) {
			return false;
		}
		const DWORD* pList = reinterpret_cast<const DWORD*>(pBuffer + position);
		const DWORD count = pList[0];
		if (count == 0 || count > (length - position) / sizeof(DWORD) - 1 || pList[1] != kHiddenMark) {
			return false;
		}
		for (DWORD i = 1; i < count; i++) {
			hidden.insert(pList[1 + i] & ~kHiddenFlag);
		}
		return true;
	}

	struct RowPacket {
		WORD count;
		std::vector<BYTE> rows;
	};
	std::vector<RowPacket> gRowPackets; // CS_ITEM_ROWS since the last CS_OPEN
	size_t gRowTotal = 0;
	bool gRowsHooked = false;

	// While the client reads the rows. It reads the ones of CS_OPEN first, then its packet object gets the content of one
	// CS_ITEM_ROWS after the other. So every row is still decoded by the client, and a packet can keep its 16-bit length
	struct {
		size_t ownRows; // Left in CS_OPEN
		size_t packet; // Index of the next CS_ITEM_ROWS
		size_t rows; // Left in the current CS_ITEM_ROWS
		void* pPacket; // The packet object while it has other content, otherwise null
		BYTE* pBuffer; // Its own content
		WORD length;
		DWORD position;
	} gReader;

	void RestorePacket() {
		if (gReader.pPacket == nullptr) {
			return;
		}
		Field<BYTE*>(gReader.pPacket, kPacketBufferOffset) = gReader.pBuffer;
		Field<WORD>(gReader.pPacket, kPacketLengthOffset) = gReader.length;
		Field<DWORD>(gReader.pPacket, kPacketPositionOffset) = gReader.position;
		gReader.pPacket = nullptr;
	}

	// CInPacket::Decode2 / Decode4, set in HookRows()
	WORD(__thiscall* _CInPacket__Decode2)(void* ecx) = nullptr;
	DWORD(__thiscall* _CInPacket__Decode4)(void* ecx) = nullptr;

	WORD __fastcall RowCount_Hook(void* pPacket, void* edx) {
		const WORD count = _CInPacket__Decode2(pPacket);
		gReader = {};
		gReader.ownRows = count;
		if (gRowTotal > (size_t)(0xFFFF - count)) {
			DEBUG(L"Too many cash shop items");
			return count;
		}
		return (WORD)(count + gRowTotal);
	}

	DWORD __fastcall RowSerial_Hook(void* pPacket, void* edx) {
		if (gReader.ownRows > 0) {
			gReader.ownRows--;
			return _CInPacket__Decode4(pPacket);
		}
		if (gReader.pPacket == nullptr) {
			gReader.pPacket = pPacket;
			gReader.pBuffer = Field<BYTE*>(pPacket, kPacketBufferOffset);
			gReader.length = Field<WORD>(pPacket, kPacketLengthOffset);
			gReader.position = Field<DWORD>(pPacket, kPacketPositionOffset);
		}
		if (gReader.rows == 0) {
			// RowCount_Hook returned the sum of these packets and none is empty, so there is always a next one
			RowPacket& next = gRowPackets[gReader.packet++];
			gReader.rows = next.count;
			Field<BYTE*>(pPacket, kPacketBufferOffset) = next.rows.data();
			Field<WORD>(pPacket, kPacketLengthOffset) = (WORD)next.rows.size();
			Field<DWORD>(pPacket, kPacketPositionOffset) = 0;
		}
		gReader.rows--;
		return _CInPacket__Decode4(pPacket);
	}

	WORD __fastcall AfterRows_Hook(void* pPacket, void* edx) {
		RestorePacket();
		return _CInPacket__Decode2(pPacket);
	}

	DWORD CallTarget(ULONG_PTR uCall) {
		return *(const BYTE*)uCall == 0xE8 ? uCall + 5 + *(const DWORD*)(uCall + 1) : 0;
	}

	bool WriteCall(ULONG_PTR uCall, void* pTarget) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)uCall, 5, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)(uCall + 1) = (DWORD)pTarget - (uCall + 5);
		VirtualProtect((void*)uCall, 5, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)uCall, 5);
		return true;
	}

	bool HookRows(ULONG_PTR uSetSaleInfo) {
		const DWORD dwDecode2 = CallTarget(uSetSaleInfo + kRowCountCall);
		const DWORD dwDecode4 = CallTarget(uSetSaleInfo + kRowSerialCall);
		if (dwDecode2 == 0 || dwDecode4 == 0 || CallTarget(uSetSaleInfo + kAfterRowsCall) != dwDecode2) {
			return false;
		}
		_CInPacket__Decode2 = reinterpret_cast<decltype(_CInPacket__Decode2)>(dwDecode2);
		_CInPacket__Decode4 = reinterpret_cast<decltype(_CInPacket__Decode4)>(dwDecode4);
		// The count comes last: without it the other two only do what the client does
		return WriteCall(uSetSaleInfo + kAfterRowsCall, AfterRows_Hook)
			&& WriteCall(uSetSaleInfo + kRowSerialCall, RowSerial_Hook)
			&& WriteCall(uSetSaleInfo + kRowCountCall, RowCount_Hook);
	}

	// A row has one byte for the label, so "none" arrives as 254 or 255 and the client would look for such a picture
	void FixLabels(void* pContext) {
		CommodityRef* pList = Field<CommodityRef*>(pContext, kCommodityOffset);
		if (pList == nullptr) {
			return;
		}
		const DWORD count = reinterpret_cast<DWORD*>(pList)[-1];
		for (DWORD i = 0; i < count; i++) {
			BYTE* pCommodity = pList[i].pCommodity;
			if (pCommodity != nullptr && Field<DWORD>(pCommodity, kClassOffset) >= 0x80) {
				Field<int>(pCommodity, kClassOffset) = -1;
			}
		}
	}

	// CWvsContext::SetSaleInfo(void *this, CInPacket *iPacket)
	void(__thiscall* _CWvsContext__SetSaleInfo)(void* ecx, void* iPacket) = nullptr;

	// The client throws on a row that is too short. The packet must have its own content back before it is destroyed
	void SetSaleInfo(void* pContext, void* pPacket) {
		__try {
			_CWvsContext__SetSaleInfo(pContext, pPacket);
		}
		__finally {
			RestorePacket();
		}
	}

	void __fastcall CWvsContext__SetSaleInfo_Hook(void* ecx, void* edx, void* iPacket) {
		std::unordered_set<DWORD> hidden;
		// The client starts from its original list every time, then applies the rows of the packet
		CommodityRef* pList = Field<CommodityRef*>(ecx, kOriginalCommodityOffset);
		const bool bMarked = PeekHiddenList(iPacket, hidden);
		if (pList != nullptr && bMarked) {
			const DWORD count = reinterpret_cast<DWORD*>(pList)[-1];
			for (DWORD i = 0; i < count; i++) {
				BYTE* pCommodity = pList[i].pCommodity;
				if (pCommodity != nullptr) {
					Field<BOOL>(pCommodity, kOnSaleOffset) = hidden.count(Field<DWORD>(pCommodity, kSNOffset)) == 0;
				}
			}
		}
		SetSaleInfo(ecx, iPacket);
		if (bMarked) {
			FixLabels(ecx);
		}
		gRowPackets.clear();
		gRowTotal = 0;
	}
}

namespace CashShop {
	void OnPacket(const BYTE* pData, size_t size) {
		const DWORD before = *(const DWORD*)pData;
		const WORD count = *(const WORD*)(pData + sizeof(DWORD));
		if (before == 0) {
			gRowPackets.clear();
			gRowTotal = 0;
		}
		if (!gRowsHooked || count == 0 || before != gRowTotal) {
			DEBUG(L"Unable to use the cash shop items of this packet");
			return;
		}
		gRowPackets.push_back({ count, std::vector<BYTE>(pData + kSize, pData + size) });
		gRowTotal += count;
	}

	bool HookSaleInfo() {
		struct SaleInfoAddresses {
			DWORD dwSetSaleInfo;
			BYTE code[8];
		};
		const SaleInfoAddresses kSaleInfo113 = { 0x00A4252F, { 0xB8, 0x8C, 0x17, 0xB1, 0x00, 0xE8, 0xE3, 0x82 } };
		const SaleInfoAddresses kSaleInfo121 = { 0x00BBD0C0, { 0xB8, 0xF8, 0x64, 0xCA, 0x00, 0xE8, 0x32, 0xFD } };
		// An unknown version uses the TMS113 addresses and fails the check below
		const SaleInfoAddresses& a = ClientVersion::Get() == ClientVersion::Id::V121 ? kSaleInfo121 : kSaleInfo113;
		// The entry check also guards the layout offsets HookRows derives from it
		if (memcmp((const void*)a.dwSetSaleInfo, a.code, sizeof(a.code)) != 0) {
			DEBUG(L"Unable find CWvsContext::SetSaleInfo");
			return false;
		}
		if (ClientVersion::Get() == ClientVersion::Id::V121) {
			kOriginalCommodityOffset = 0x3B6C;
			kOnSaleOffset = 0x4C;
			kClassOffset = 0x50;
		}
		kCommodityOffset = kOriginalCommodityOffset + sizeof(DWORD);
		gRowsHooked = HookRows(a.dwSetSaleInfo);
		if (!gRowsHooked) {
			DEBUG(L"Unable to hook the rows of CWvsContext::SetSaleInfo");
		}
		SADDR(&_CWvsContext__SetSaleInfo, (ULONG_PTR)a.dwSetSaleInfo);
		return SHOOK(true, &_CWvsContext__SetSaleInfo, CWvsContext__SetSaleInfo_Hook);
	}
}
