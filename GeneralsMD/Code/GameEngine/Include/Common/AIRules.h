// GeneralsX @feature Bluejanis 18/12/2026 Replays name the AI rules they were recorded with.
#pragma once

// The replay header starts with "GX=<rules>;". Replays without it follow the retail rules.
enum AIRules
{
	AI_RULES_RETAIL = 0,
	AI_RULES_TEAM_STRATEGY = 165,
	AI_RULES_WING_STRATEGY,
	AI_RULES_WING_SUPPORT,
	AI_RULES_WING_COORDINATION,
	AI_RULES_WING_TACTICS,
	AI_RULES_WING_FORMATION,
	AI_RULES_WING_ROUTES,
	AI_RULES_MASS_STRIKES,
	AI_RULES_CURRENT = AI_RULES_MASS_STRIKES
};
