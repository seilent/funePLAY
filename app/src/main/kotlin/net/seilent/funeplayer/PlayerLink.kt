package net.seilent.funeplayer

import android.content.Context
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import net.seilent.funeplayer.client.FuneClient
import net.seilent.funeplayer.launcher.Prefs
import net.seilent.funeplayer.ui.settings.Look
import net.seilent.funekit.api.Quickplay
import net.seilent.funekit.screens.host.ApiQuickplay
import net.seilent.funekit.screens.host.QpSource
import net.seilent.funekit.screens.music.MusicSource

object PlayerLink {
    @Volatile
    private var context: Context? = null

    private val client: FuneClient by lazy { FuneClient(checkNotNull(context), Dispatchers.IO).also { it.bind() } }

    val scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.Main)

    private val music: MusicSource by lazy {
        client.let {
            val prefs = Prefs.of(checkNotNull(context)).values
            val quickplayOn = object : Quickplay by it.quickplay {
                override val available: StateFlow<Boolean> = prefs.map { v -> Look.of(v).quickplay }.stateIn(CoroutineScope(Dispatchers.Default), SharingStarted.Eagerly, Look.of(prefs.value).quickplay)
            }
            MusicSource(
                it.library, it.player, quickplayOn, it.favorites, it.playlists, it.lyrics, it.settings, it.eq,
                it.scrobbling, it.modes, correction = it.correction, bluetoothEq = it.bluetoothEq,
                bluetoothCorrection = it.bluetoothCorrection,
            )
        }
    }

    private val quickplay: QpSource by lazy { client.let { ApiQuickplay(it.library, it.player, it.quickplay) } }

    fun of(context: Context): FuneClient {
        if (this.context == null) this.context = context.applicationContext
        return client
    }

    fun music(context: Context): MusicSource {
        of(context)
        return music
    }

    fun quickplay(context: Context): QpSource {
        of(context)
        return quickplay
    }
}
