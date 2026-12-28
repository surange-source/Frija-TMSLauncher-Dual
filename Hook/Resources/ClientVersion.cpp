#include "pch.h"
#include "ClientVersion.h"

namespace {
	ClientVersion::Id gId = ClientVersion::Id::Unknown;

	// One function entry per version, checked by its first bytes. Each exists
	// in the other version at a different address with different code, so a
	// miss in both stays Unknown and disables the features.
	const DWORD kGetEVA121 = 0x0084D2E7; // SecondaryStat::GetEVA
	const BYTE kGetEVA121Code[] = { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1, 0x57 };
	const DWORD kDoActiveSkill113 = 0x009863AF; // CUserLocal::DoActiveSkill
	const BYTE kDoActiveSkill113Code[] = { 0xB8, 0xC4, 0x47, 0xB0, 0x00, 0xE8, 0x63, 0x44 };
}

namespace ClientVersion {
	bool Init() {
		// The patterns are absent in the other version, so the order only matters
		// for a client that has neither, which stays Unknown and disables the features
		if (memcmp((const void*)kGetEVA121, kGetEVA121Code, sizeof(kGetEVA121Code)) == 0) {
			gId = Id::V121;
		}
		else if (memcmp((const void*)kDoActiveSkill113, kDoActiveSkill113Code, sizeof(kDoActiveSkill113Code)) == 0) {
			gId = Id::V113;
		}
		else {
			gId = Id::Unknown;
		}
		DEBUG(L"Client version detected");
		SCANRES(static_cast<ULONG_PTR>(gId));
		return gId != Id::Unknown;
	}

	Id Get() {
		return gId;
	}
}
