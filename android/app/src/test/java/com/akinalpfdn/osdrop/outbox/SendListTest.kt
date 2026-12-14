package com.akinalpfdn.osdrop.outbox

import com.akinalpfdn.osdrop.core.SendOutcome
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SendListTest {
    @Test
    fun `should give sends of a new mesh keys of their own when core numbers them from 1 again`() {
        // The crash on the phone: "Key out-1 was already used" after the app came back to the front.
        val list = SendList()
        list.started(sendId = 1, to = "Mac", count = 1)
        list.meshStopped()
        list.started(sendId = 1, to = "Mac", count = 2)
        val keys = list.sends.value.map { it.listKey }
        assertEquals(keys.distinct(), keys)
    }

    @Test
    fun `should end the sends of a stopped mesh as failed`() {
        val list = SendList()
        list.started(sendId = 1, to = "PC", count = 1)
        list.meshStopped()
        assertEquals(SendOutcome.Failed, list.sends.value.single().outcome)
    }

    @Test
    fun `should end only the current mesh's send when an earlier one had the same number`() {
        val list = SendList()
        list.started(sendId = 1, to = "Mac", count = 1)
        list.finished(sendId = 1, outcome = SendOutcome.Declined)
        list.meshStopped()
        list.started(sendId = 1, to = "Mac", count = 3)
        assertNull(list.sends.value.last().outcome)
        list.finished(sendId = 1, outcome = SendOutcome.Received)
        assertEquals(listOf(SendOutcome.Declined, SendOutcome.Received), list.sends.value.map { it.outcome })
    }
}
