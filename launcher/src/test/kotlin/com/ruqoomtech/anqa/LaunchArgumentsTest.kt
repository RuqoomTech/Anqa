package com.ruqoomtech.anqa

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Test

// MainActivity's extras to the native side's arguments (#92).
class LaunchArgumentsTest {
    @Test
    fun runtimeAndGame() {
        assertArrayEquals(arrayOf<String>(), launchArguments(null, null))
        assertArrayEquals(arrayOf("ps1"), launchArguments("ps1", null))
        assertArrayEquals(arrayOf("ps1", "ridge-racer-ntsc-u"), launchArguments("ps1", "ridge-racer-ntsc-u"))
        assertArrayEquals(arrayOf("ps1", "ridge-racer-ntsc-u"), launchArguments(null, "ridge-racer-ntsc-u"))
        assertArrayEquals(arrayOf("test", "x"), launchArguments("test", "x"))  // refused natively
    }
}
