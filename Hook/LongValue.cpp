#include "pch.h"
#include "LongValue.h"
#include "Resources/ClientVersion.h"

#include <climits>

namespace {
	// PCOM.dll, as offsets because it could be loaded at another address.
	// TMS121's PCOM.dll (timestamp 0x4C8F465A) reads values with a restructured layout (typed readers through the
	// archive vtable, the compressed int read inlined), so no verified offsets are known for it yet and the check
	// below fails there, which disables this feature on TMS121 only.
	struct PcomAddresses {
		DWORD dwTimeStamp;
		DWORD dwReadBytes;
		DWORD dwReadInt;
		DWORD dwTypeCalls[2]; // The two functions that read a value: first its type, then the number
		DWORD dwIntCalls[2];
	};
	const PcomAddresses kPcom113 = { 0x4BB30A44, 0x8A10, 0xC0AB, { 0xA708, 0xD406 }, { 0xA887, 0xD595 } };
	const PcomAddresses kPcom121 = { 0x4C8F465A, 0, 0, { 0, 0 }, { 0, 0 } };
	const PcomAddresses& Addresses() {
		return ClientVersion::Get() == ClientVersion::Id::V121 ? kPcom121 : kPcom113;
	}

	const BYTE kTypeInt = 3; // VT_I4
	const BYTE kTypeLong = 20; // VT_I8, unknown to the client
	const char kNotCompressed = -128; // The number follows in full. Any other value is the number itself

	// The type is read right before the number, by the same thread
	static thread_local bool bLong = false;

	// TMS113 void __thiscall ReadBytes(void *pArchive, void *pBuffer, DWORD dwLength). Throws if the data ends
	static void(__thiscall* _ReadBytes)(void* pArchive, void* pBuffer, DWORD dwLength) = nullptr;
	void __fastcall ReadType_Hook(void* pArchive, void* edx, BYTE* pType, DWORD dwLength) {
		_ReadBytes(pArchive, pType, dwLength);
		bLong = *pType == kTypeLong;
		if (bLong) {
			*pType = kTypeInt; // The code of the client expects an INT everywhere
		}
	}

	// TMS113 void __thiscall ReadInt(void *pArchive, int *pValue)
	static void(__thiscall* _ReadInt)(void* pArchive, int* pValue) = nullptr;
	void __fastcall ReadInt_Hook(void* pArchive, void* edx, int* pValue) {
		if (!bLong) {
			_ReadInt(pArchive, pValue);
			return;
		}
		bLong = false;
		char cValue;
		_ReadBytes(pArchive, &cValue, sizeof(cValue));
		long long nValue = cValue;
		if (cValue == kNotCompressed) {
			_ReadBytes(pArchive, &nValue, sizeof(nValue));
		}
		*pValue = (int)max(INT_MIN, min(INT_MAX, nValue)); // The server does the same
	}

	// The client loads it later. It stays loaded, so that is the same one
	BYTE* LoadPCOM() {
		wchar_t sPath[MAX_PATH];
		const DWORD dwLength = GetModuleFileNameW(nullptr, sPath, MAX_PATH);
		wchar_t* pName = dwLength != 0 && dwLength < MAX_PATH ? wcsrchr(sPath, L'\\') : nullptr;
		if (pName == nullptr) {
			return nullptr;
		}
		pName[1] = 0;
		return wcscat_s(sPath, L"PCOM.dll") == 0 ? (BYTE*)LoadLibraryW(sPath) : nullptr;
	}

	bool IsCall(const BYTE* pBase, DWORD dwCall, DWORD dwTarget) {
		return pBase[dwCall] == 0xE8 && *(const DWORD*)(pBase + dwCall + 1) == dwTarget - (dwCall + 5);
	}

	bool CheckPCOM(const BYTE* pBase) {
		const IMAGE_NT_HEADERS* pHeaders = (const IMAGE_NT_HEADERS*)(pBase + ((const IMAGE_DOS_HEADER*)pBase)->e_lfanew);
		if (pHeaders->FileHeader.TimeDateStamp != Addresses().dwTimeStamp) {
			return false;
		}
		for (DWORD dwCall : Addresses().dwTypeCalls) {
			if (!IsCall(pBase, dwCall, Addresses().dwReadBytes)) {
				return false;
			}
		}
		for (DWORD dwCall : Addresses().dwIntCalls) {
			if (!IsCall(pBase, dwCall, Addresses().dwReadInt)) {
				return false;
			}
		}
		return true;
	}

	bool SetCall(BYTE* pBase, DWORD dwCall, const void* pTarget) {
		BYTE* pAddress = pBase + dwCall + 1;
		DWORD dwProtect;
		if (!VirtualProtect(pAddress, sizeof(DWORD), PAGE_EXECUTE_READWRITE, &dwProtect)) {
			return false;
		}
		*(DWORD*)pAddress = (DWORD)pTarget - (DWORD)(pAddress + sizeof(DWORD));
		VirtualProtect(pAddress, sizeof(DWORD), dwProtect, &dwProtect);
		FlushInstructionCache(GetCurrentProcess(), pAddress, sizeof(DWORD));
		return true;
	}
}

namespace LongValue {
	bool Hook() {
		BYTE* pBase = LoadPCOM();
		if (pBase == nullptr || !CheckPCOM(pBase)) {
			DEBUG(L"Unable to match PCOM.dll");
			return false;
		}
		SADDR(&_ReadBytes, (ULONG_PTR)(pBase + Addresses().dwReadBytes));
		SADDR(&_ReadInt, (ULONG_PTR)(pBase + Addresses().dwReadInt));
		// The types last, so that no LONG is read as an INT if one of them fails
		for (DWORD dwCall : Addresses().dwIntCalls) {
			if (!SetCall(pBase, dwCall, ReadInt_Hook)) {
				return false;
			}
		}
		for (DWORD dwCall : Addresses().dwTypeCalls) {
			if (!SetCall(pBase, dwCall, ReadType_Hook)) {
				return false;
			}
		}
		return true;
	}
}
