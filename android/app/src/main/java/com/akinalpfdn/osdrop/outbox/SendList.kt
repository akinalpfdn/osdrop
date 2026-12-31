package com.akinalpfdn.osdrop.outbox

import com.akinalpfdn.osdrop.core.SendOutcome
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/**
 * The sends from this phone, as the home and share screens list them. Core numbers sends from 1
 * again in every mesh, and the mesh starts again each time the app comes to the front, so a send
 * number names a send only within its mesh: each row gets a number of its own for the list, and
 * the sends a stopped mesh left on their way end with it.
 */
class SendList {
    private var lastKey = 0L
    private val mutableSends = MutableStateFlow<List<OutgoingSend>>(emptyList())
    val sends: StateFlow<List<OutgoingSend>> = mutableSends.asStateFlow()

    /** A send of the current mesh began. */
    @Synchronized
    fun started(sendId: Long, to: String, count: Int) {
        val send = OutgoingSend(key = ++lastKey, id = sendId, to = to, count = count)
        mutableSends.update { it + send }
    }

    /** A send of the current mesh ended; one of an earlier mesh with the same number is left alone. */
    @Synchronized
    fun finished(sendId: Long, outcome: SendOutcome) {
        mutableSends.update { list ->
            list.map { if (it.id == sendId && it.outcome == null) it.copy(outcome = outcome) else it }
        }
    }

    /** The mesh stopped: the computers stop fetching what it was sending. */
    @Synchronized
    fun meshStopped() {
        mutableSends.update { list -> list.map { if (it.outcome == null) it.copy(outcome = SendOutcome.Failed) else it } }
    }
}
