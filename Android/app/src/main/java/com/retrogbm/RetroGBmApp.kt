package com.retrogbm

import android.app.Application

class RetroGBmApp : Application() {

    override fun onCreate() {
        super.onCreate()
        instance = this

        recentHosts = RecentHosts(this)

        val logger = LoggerWrapper()
        logger.initializeLogger()
    }

    // Hosts this phone joined for link play
    lateinit var recentHosts: RecentHosts
        private set

    companion object {
        private var instance: RetroGBmApp? = null

        fun getInstance(): RetroGBmApp {
            return instance ?: throw IllegalStateException("RetroGBmApp is not initialized yet")
        }
    }
}