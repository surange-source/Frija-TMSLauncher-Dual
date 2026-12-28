#pragma once

// The buttons of the stat and skill window that spend points, TMS113 and TMS121
namespace PointAllocation {
	// Every click adds a point
	bool RemoveInterval();
	// The automatic distribution gives all points to the primary stat of the job
	bool HookPrimaryStat();
	// Skill points can be spent on a later job before those of the earlier jobs are used up.
	// Only checks the client, nothing is changed until EnableAnyJob. Hook.ini decides
	bool HookAnyJob();
	bool EnableAnyJob(bool bEnable);
}
