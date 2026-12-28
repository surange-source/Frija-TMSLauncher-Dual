#include "pch.h"
#include "ChatBalloon.h"
#include "com/com.h"
#include "Resources/ClientVersion.h"

#include <algorithm>

namespace {
	// In the function that draws a balloon. Its variables are reached through its ebp; their offsets differ per version.
	// mov ecx, [ebp-rowHeight]; imul ecx, [ebp-rowCount], after the text is split into lines and before the size is calculated.
	// call dword ptr [eax+80h], IWzCanvas::Copy of the head, n, the arrow, s and c. The sides and corners follow Addresses().nMiddle by themselves.
	struct ChatAddresses {
		DWORD dwBalloon;
		DWORD dwSize;
		DWORD dwTileCopies[5];
		int nN, nNE, nC, nE, nS, nSE;
		int nHead; // nullptr if the balloon has none
		int nArrow; // nullptr if the balloon has none
		int nLeft; // Width of the left side
		int nTop;
		int nTileWidth; // Of n
		int nTileCount; // Tiles in a row, with the head or the arrow as one of them
		int nMiddle; // Width between the sides, tile width * tile count
		int nRowHeight;
		int nRowCount;
		BYTE sizeCode[10];
		BYTE entry[16];
	};
	const ChatAddresses kChat113 = {
		0x0048B8DC, 0x0048C55C, { 0x0048C767, 0x0048C803, 0x0048C8DD, 0x0048C981, 0x0048CB16 },
		-0x40, -0x28, -0x7C, -0x4C, -0x38, -0x2C, -0x6C, -0x3C, -0x64, -0x48, -0x98, -0x50, -0x9C, -0x70, -0xB8,
		{ 0x8B, 0x4D, 0x90, 0x0F, 0xAF, 0x8D, 0x48, 0xFF, 0xFF, 0xFF },
		{ 0xB8, 0xE1, 0x9C, 0xAA, 0x00, 0xE8, 0x36, 0xEF, 0x5F, 0x00, 0x81, 0xEC, 0xDC, 0x00, 0x00, 0x00 },
	};
	const ChatAddresses kChat121 = {
		0x004A4850, 0x004A54E9, { 0x004A56F1, 0x004A578D, 0x004A5864, 0x004A5905, 0x004A5A9A },
		-0x38, -0x20, -0x70, -0x48, -0x44, -0x24, -0x68, -0x3C, -0x64, -0x4C, -0x84, -0x30, -0x98, -0x6C, -0xB4,
		{ 0x8B, 0x4D, 0x94, 0x0F, 0xAF, 0x8D, 0x4C, 0xFF, 0xFF, 0xFF },
		{ 0xB8, 0x31, 0xF0, 0xC2, 0x00, 0xE8, 0xA2, 0x85, 0x76, 0x00, 0x81, 0xEC, 0xD8, 0x00, 0x00, 0x00 },
	};
	// An unknown version uses the TMS113 addresses and fails every check below
	const ChatAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kChat121 : kChat113;
	}
	const BYTE kCopyCode[6] = { 0xFF, 0x90, 0x80, 0x00, 0x00, 0x00 };

	struct Piece {
		IWzCanvas* pCanvas = nullptr;
		int nWidth = 0;
		int nHeight = 0;
		int nX = 0; // Origin
		int nY = 0;
	};

	// The balloon that is being drawn, if the client can't do it by itself. It draws one at a time, in the main thread
	struct Frame {
		bool bActive = false;
		bool bDrawn = false;
		Piece n, ne, c, e, s, se, head, arrow;
		int nLeft = 0;
		int nTop = 0;
		int nMiddle = 0;
		int nBeforeCenter = 0; // Width of the tiles before the head and the arrow
		int nRowHeight = 0;
		int nRowCount = 0;
	};
	static Frame frame;

	template <typename T>
	T& Local(BYTE* pEbp, int nOffset) {
		return *reinterpret_cast<T*>(pEbp + nOffset);
	}

	_variant_t Missing() {
		return _variant_t((long)DISP_E_PARAMNOTFOUND, VT_ERROR);
	}

	bool Read(BYTE* pEbp, int nOffset, Piece& piece) {
		IWzCanvas* pCanvas = Local<IWzCanvas*>(pEbp, nOffset);
		UINT width = 0;
		UINT height = 0;
		if (pCanvas == nullptr || FAILED(pCanvas->get_width(&width)) || FAILED(pCanvas->get_height(&height)) ||
			FAILED(pCanvas->get_cx(&piece.nX)) || FAILED(pCanvas->get_cy(&piece.nY)) || width == 0 || height == 0) {
			return false;
		}
		piece.pCanvas = pCanvas;
		piece.nWidth = width;
		piece.nHeight = height;
		return true;
	}

	// The client gives every tile, the head and the arrow the width of n, and draws a tile over what is wider.
	// Newer balloons are made for another layout:
	// - A head that is wider than a tile makes the balloon wider.
	// - An arrow that is one pixel narrower makes the lower edge one pixel shorter than the upper one, and ne and e
	//   make up for it with an origin of -1
	// So the width between the sides follows from the upper edge, which has to end where ne starts
	void __cdecl SetSize(BYTE* pEbp) {
		frame = Frame();
		if (!Read(pEbp, Addresses().nN, frame.n) || !Read(pEbp, Addresses().nNE, frame.ne) || !Read(pEbp, Addresses().nC, frame.c) ||
			!Read(pEbp, Addresses().nE, frame.e) || !Read(pEbp, Addresses().nS, frame.s) || !Read(pEbp, Addresses().nSE, frame.se)) {
			return;
		}
		const bool bHead = Read(pEbp, Addresses().nHead, frame.head);
		const bool bArrow = Read(pEbp, Addresses().nArrow, frame.arrow);
		const int nTile = Local<int>(pEbp, Addresses().nTileWidth);
		const int nHead = bHead ? frame.head.nWidth : nTile;
		// Every other balloon looks the way it always did
		if (nHead <= nTile && frame.ne.nX >= 0 && (!bArrow || frame.arrow.nWidth >= frame.s.nWidth) &&
			frame.c.nX == 0 && frame.c.nWidth >= nTile) {
			return;
		}
		const int nCount = Local<int>(pEbp, Addresses().nTileCount);
		frame.nLeft = Local<int>(pEbp, Addresses().nLeft);
		frame.nTop = Local<int>(pEbp, Addresses().nTop);
		frame.nRowHeight = Local<int>(pEbp, Addresses().nRowHeight);
		frame.nRowCount = Local<int>(pEbp, Addresses().nRowCount);
		frame.nBeforeCenter = nCount / 2 * nTile;
		frame.nMiddle = (nCount - 1) * nTile + nHead + (std::min)(frame.ne.nX, 0);
		frame.bActive = true;
		Local<int>(pEbp, Addresses().nMiddle) = frame.nMiddle;
	}

	void Copy(IWzCanvas* pCanvas, const Piece& piece, int x, int y) {
		pCanvas->raw_Copy(x, y, piece.pCanvas, _variant_t(255L));
	}

	// Tiles from x to nEnd. The last one is cut off, because the pieces are transparent and would show through each other
	void Fill(IWzCanvas* pCanvas, const Piece& tile, int x, int nEnd, int y) {
		for (; x + tile.nWidth <= nEnd; x += tile.nWidth) {
			Copy(pCanvas, tile, x, y - tile.nY);
		}
		if (x < nEnd) {
			const int nWidth = nEnd - x;
			pCanvas->raw_CopyEx(x, y - tile.nY, tile.pCanvas, (CANVAS_ALPHATYPE)255, nWidth, tile.nHeight,
				0, 0, nWidth, tile.nHeight, Missing());
		}
	}

	void DrawEdge(IWzCanvas* pCanvas, const Piece& tile, const Piece& center, int y, int nEnd) {
		int x = frame.nLeft;
		if (center.pCanvas != nullptr) {
			const int nCenter = x + frame.nBeforeCenter - center.nX;
			Fill(pCanvas, tile, x, nCenter, y);
			Copy(pCanvas, center, nCenter, y - center.nY);
			x = nCenter + center.nWidth;
		}
		Fill(pCanvas, tile, x, nEnd, y);
	}

	// Draws everything between the sides at the first tile and skips the tiles of the client. The corners come later
	bool __cdecl DrawTiles(IWzCanvas* pCanvas) {
		if (!frame.bActive) {
			return false;
		}
		if (!frame.bDrawn) {
			frame.bDrawn = true;
			const int nRight = frame.nLeft + frame.nMiddle;
			const int nBottom = frame.nTop + frame.nRowCount * frame.nRowHeight;
			DrawEdge(pCanvas, frame.n, frame.head, frame.nTop, nRight - frame.ne.nX);
			DrawEdge(pCanvas, frame.s, frame.arrow, nBottom, nRight - frame.se.nX);
			for (int y = frame.nTop; y < nBottom; y += frame.nRowHeight) {
				Fill(pCanvas, frame.c, frame.nLeft, nRight - frame.e.nX, y);
			}
		}
		return true;
	}

	__declspec(naked) void Size_Hook() {
		__asm {
			push ebp
			call SetSize
			add esp, 4
			mov ecx, [ebp - 0x70]
			imul ecx, [ebp - 0xB8]
			ret
		}
	}

	__declspec(naked) void Size_Hook121() {
		__asm {
			push ebp
			call SetSize
			add esp, 4
			mov ecx, [ebp - 0x6C]
			imul ecx, [ebp - 0xB4]
			ret
		}
	}

	// HRESULT __stdcall IWzCanvas::Copy(IWzCanvas *this, int nLeft, int nTop, IWzCanvas *pSource, VARIANT vAlpha)
	__declspec(naked) void TileCopy_Hook() {
		__asm {
			push dword ptr [esp + 4]
			call DrawTiles
			add esp, 4
			test al, al
			jnz drawn
			mov eax, [esp + 4]
			mov eax, [eax]
			jmp dword ptr [eax + 0x80]
		drawn:
			xor eax, eax
			ret 0x20
		}
	}

	// call pTarget, then nop
	bool WriteCall(DWORD dwAddress, void* pTarget, size_t nSize) {
		DWORD dwProtect;
		if (!VirtualProtect((void*)dwAddress, nSize, PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		memset((void*)dwAddress, 0x90, nSize);
		*(BYTE*)dwAddress = 0xE8;
		*(DWORD*)(dwAddress + 1) = (DWORD)pTarget - (dwAddress + 5);
		VirtualProtect((void*)dwAddress, nSize, dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), (void*)dwAddress, nSize);
		return true;
	}

	// Nothing is changed unless all of the code is where it should be
	bool CheckClient() {
		const ChatAddresses& a = Addresses();
		if (memcmp((const void*)a.dwBalloon, a.entry, sizeof(a.entry)) != 0 || memcmp((const void*)a.dwSize, a.sizeCode, sizeof(a.sizeCode)) != 0) {
			return false;
		}
		for (DWORD dwAddress : a.dwTileCopies) {
			if (memcmp((const void*)dwAddress, kCopyCode, sizeof(kCopyCode)) != 0) {
				return false;
			}
		}
		return true;
	}
}

namespace ChatBalloon {
	bool Hook() {
		if (!CheckClient()) {
			DEBUG(L"Unable to match the chat balloon function of the client");
			return false;
		}
		const ChatAddresses& a = Addresses();
		// The size last: without it no balloon is active and the tiles are copied as before
		for (DWORD dwAddress : a.dwTileCopies) {
			if (!WriteCall(dwAddress, TileCopy_Hook, sizeof(kCopyCode))) {
				return false;
			}
		}
		void* pSizeHook = ClientVersion::Get() == ClientVersion::Id::V121 ? (void*)Size_Hook121 : (void*)Size_Hook;
		return WriteCall(a.dwSize, pSizeHook, sizeof(a.sizeCode));
	}
}
