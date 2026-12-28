#include "pch.h"
#include "ResMan.h"

#include "Resources/ClientVersion.h"

namespace {

	// The data of a Ztl_bstr_t. The callee releases the reference it gets
	struct BstrData {
		const wchar_t* sWide;
		const char* sNarrow;
		LONG nRefCount;
	};

	// TMS113 VARIANTARG *__thiscall IWzResMan::GetObjectA(struct IUnknown *this, VARIANTARG *pvargDest, int *a3, _DWORD *a4, _DWORD *a5);
	// GMS95 Ztl_variant_t *__thiscall IWzResMan::GetObjectA(IWzResMan *this,Ztl_variant_t *result, Ztl_bstr_t sUOL, const Ztl_variant_t *vParam, const Ztl_variant_t *vAux)
	_variant_t* (__thiscall* _IWzResMan__GetObjectA)(void* ecx, _variant_t* result, BstrData* sUOL, _variant_t* vParam, _variant_t* vAux) = nullptr;

	// TMS113 VARIANTARG *__thiscall IWzProperty::GetItem(struct IUnknown *this, VARIANTARG *pvargDest, int *a3)
	// GMS95 Ztl_variant_t *__thiscall IWzProperty::GetItem(IWzProperty *this, Ztl_variant_t *result, Ztl_bstr_t sPath)
	_variant_t* (__thiscall* _IWzProperty__GetItem)(void* ecx, _variant_t* result, std::wstring* sPath) = nullptr;

	// HookEx::GetResMan reads a null pointer if HookEx::Mount failed for this client
	void* GetResMan() {
		__try {
			return HookEx::GetResMan();
		}
		__except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
			return nullptr;
		}
	}

}

namespace ResMan {

	bool Extend() {
		struct ResManAddresses {
			DWORD dwGetObjectA;
			BYTE getObjectACode[8];
			DWORD dwGetItem;
			BYTE getItemCode[8];
		};
		const ResManAddresses kResMan113 = {
			0x00404A75, { 0xB8, 0x20, 0xED, 0xA9, 0x00, 0xE8, 0x9D, 0x5D },
			0x0040481D, { 0xB8, 0x9C, 0xEC, 0xA9, 0x00, 0xE8, 0xF5, 0x5F },
		};
		const ResManAddresses kResMan121 = {
			0x00403AE9, { 0xB8, 0x34, 0x24, 0xC2, 0x00, 0xE8, 0x09, 0x93 },
			0x00403830, { 0xB8, 0x0C, 0x24, 0xC2, 0x00, 0xE8, 0xC2, 0x95 },
		};
		// An unknown version uses the TMS113 addresses and fails every check below
		const ResManAddresses& a = ClientVersion::Get() == ClientVersion::Id::V121 ? kResMan121 : kResMan113;
		if (memcmp((const void*)a.dwGetObjectA, a.getObjectACode, sizeof(a.getObjectACode)) != 0 ||
			memcmp((const void*)a.dwGetItem, a.getItemCode, sizeof(a.getItemCode)) != 0) {
			return false;
		}
		SADDR(&_IWzResMan__GetObjectA, (ULONG_PTR)a.dwGetObjectA);
		SADDR(&_IWzProperty__GetItem, (ULONG_PTR)a.dwGetItem);
		return true;
	}

	_variant_t GetObjectA(std::wstring wsPath) {
		_variant_t vResult;
		_variant_t vParam;
		_variant_t bAux;
		void* pResMan = GetResMan();
		if (pResMan == nullptr || _IWzResMan__GetObjectA == nullptr) {
			DEBUG(L"The resource manager isn't available in this client");
			return vResult;
		}
		BstrData path = { wsPath.c_str(), nullptr, 2 }; // One reference is left, so the client doesn't free it
		_IWzResMan__GetObjectA(pResMan, &vResult, &path, &vParam, &bAux);
		return vResult;
	}

	bool Exists(const wchar_t* sPath) {
		// The method behind IWzResMan::GetObjectA, which turns its result into an exception
		typedef HRESULT(__stdcall* GetObject_t)(void* pThis, BSTR sPath, VARIANT vParam, VARIANT vAux, VARIANT* pResult);
		const size_t kGetObjectSlot = 0x1C / sizeof(void*);
		void* pResMan = GetResMan();
		if (pResMan == nullptr) {
			return true;
		}
		const GetObject_t pGetObject = (*reinterpret_cast<GetObject_t**>(pResMan))[kGetObjectSlot];
		_variant_t vResult;
		return SUCCEEDED(pGetObject(pResMan, _bstr_t(sPath), vtMissing, vtMissing, &vResult)) && vResult.vt != VT_EMPTY;
	}

	void FlushCache(DWORD dwAge) {
		typedef HRESULT(__stdcall* FlushCachedObjects_t)(void* pThis, int tFlush);
		const size_t kFlushCachedObjectsSlot = 0x24 / sizeof(void*);
		void* pResMan = GetResMan();
		if (pResMan != nullptr) {
			(*reinterpret_cast<FlushCachedObjects_t**>(pResMan))[kFlushCachedObjectsSlot](pResMan, (int)dwAge);
		}
	}

	IUnknown* GetUnknown(_variant_t* tagVar) {
		if (tagVar->vt == VT_EMPTY) {
			return nullptr;
		}
		return reinterpret_cast<IUnknown*>(HookEx::GetUnknown(tagVar, false, false));
	}

	IWzPropertyPtr GetWzImage(std::wstring wsPath) {
		_variant_t tagVar = GetObjectA(wsPath);
		IUnknown* pUnknown = GetUnknown(&tagVar);
		if (pUnknown == nullptr) {
			return nullptr;
		}
		return IWzPropertyPtr(pUnknown);
	}

	IWzPropertyPtr GetProperty(IWzProperty* pParent, const wchar_t* sName) {
		_variant_t value;
		if (pParent == nullptr || FAILED(pParent->get_item(_bstr_t(sName), &value)) ||
			(value.vt != VT_UNKNOWN && value.vt != VT_DISPATCH) || value.punkVal == nullptr) {
			return nullptr;
		}
		IWzPropertyPtr pResult;
		value.punkVal->QueryInterface(&pResult);
		return pResult;
	}

	IWzCanvasPtr GetCanvas(std::wstring wsPath) {
		// The client throws when the path is missing
		try {
			_variant_t tagVar = GetObjectA(wsPath);
			return IWzCanvasPtr(GetUnknown(&tagVar));
		}
		catch (...) {
			return nullptr;
		}
	}

	std::set<std::wstring> GetWzImageEnum(IWzPropertyPtr pProperty) {
		std::set<std::wstring> result;
		IUnknownPtr pUnkEnum;
		CHECK_HRESULT(pProperty->get__NewEnum(&pUnkEnum));
		IEnumVARIANTPtr pEnum = pUnkEnum;
		_variant_t tagVar;
		ULONG fetched = 0;
		while (pEnum && pEnum->Next(1, tagVar.GetAddress(), &fetched) == S_OK && fetched == 1) {
			if (tagVar.vt == VT_BSTR) {
				result.insert(tagVar.bstrVal);
			}
			else {
				SCANRES(tagVar.vt);
				break;
			}
		}
		return result;
	}
}