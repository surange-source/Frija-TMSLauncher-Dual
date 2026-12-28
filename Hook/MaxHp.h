#pragma once

// The client keeps the HP and MP of the player and their maximum in 16 bits and never counts more than 30000. With this
// they go up to 999,999, if the server sends them (TMS113 and TMS121; the TMS121 slots are still 16-bit TSecType<short>,
// only the read/write sites moved).
namespace MaxHp {
	bool Raise();
}
