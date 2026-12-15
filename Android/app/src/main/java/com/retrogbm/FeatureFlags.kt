package com.retrogbm

// Features that are still being built. Each flag is on in Debug builds only,
// so unfinished work does not reach a release. Remove a flag once its feature ships.
object FeatureFlags {
    val GameBoyAdvance: Boolean = BuildConfig.DEBUG
}
