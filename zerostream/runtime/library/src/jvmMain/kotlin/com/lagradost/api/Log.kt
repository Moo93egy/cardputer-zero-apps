package com.lagradost.api

// ZeroStream: writes to stderr instead of stdout.
actual object Log {
    actual fun d(tag: String, message: String) = Unit
    actual fun i(tag: String, message: String) = System.err.println("I $tag: $message")
    actual fun w(tag: String, message: String) = System.err.println("W $tag: $message")
    actual fun e(tag: String, message: String) = System.err.println("E $tag: $message")
}
