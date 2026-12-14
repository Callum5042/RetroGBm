#pragma once

// Features that are still being built. Each flag is on in Debug builds only,
// so unfinished work does not reach a release. Remove a flag once its feature ships.
namespace FeatureFlags
{
#ifdef _DEBUG
	constexpr bool GameBoyAdvance = true;
#else
	constexpr bool GameBoyAdvance = false;
#endif
}
